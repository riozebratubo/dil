# Checking the AT-SPI bridge on a Linux desktop

The Linux screen-reader bridge (2026-12-29) was written on Windows. Its C++ was checked for syntax with clang and
nothing more: it has not been built for Linux, linked or run. rdil's port of the same logic has unit tests that
pass (`cargo test -p rdil-dbus --features atspi`), so the object model is exercised; the socket, the registry and
a real screen reader are not. This is how to check both on a Linux machine.

What was added, and where:

| What | Files |
| --- | --- |
| The bridge: the objects, the events, the connection | `dil/support/linux/dil_a11y_atspi.h`, `.cpp` |
| One handler for a folder of object paths | `dil/support/dil_dbus.h`, `.cpp` (`Connection::export_tree`) |
| The host: the bus's socket in the loop's `poll()`, `update()` after a frame, taps into the next | `dil/app/dil_app_linux.cpp` (`lx::atspi::`) |
| The build: the source in, and out again without `ACCESSIBILITY` | `dil/CMakeLists.txt`, `dil/cmake/dil_a11y.cmake` |
| A driver from outside the process | `tools/linux/atspi-smoke.py` |
| A test of `export_tree` | `dil/support/test/dbus/dbus_test.cpp` (`a_tree_answers_for_every_path_under_it`) |

## 1. Build

`samples/blank` does not say `ACCESSIBILITY`, and it is the smallest thing to drive: add the word to a copy.

```sh
cp -r samples/blank samples/blank-ax
sed -i 's|DIL     ${CMAKE_CURRENT_SOURCE_DIR}/blank.dil)|DIL     ${CMAKE_CURRENT_SOURCE_DIR}/blank.dil\n    ACCESSIBILITY)|' samples/blank-ax/CMakeLists.txt
./build.sh --platform linux --no-appimage samples/blank-ax    # (delete the copy afterwards)
./build.sh --platform linux --no-appimage samples/a11yguide   # says ACCESSIBILITY already
./build.sh --platform linux --no-appimage samples/demo        # without it: must still build and link
```

A compile error in `dil_a11y_atspi.cpp` or in the new lines of `dil_app_linux.cpp` is the first thing to report
back. The places most likely to need a touch:

- `dil_app_linux.cpp`: the frame function's names (`win`, `fb_w`, `fb_h`, `next`, `screen()`) and the loop's
  (`fds`, `nfds`, `pr`) were read from the source, not compiled against.
- A sample without `ACCESSIBILITY` must not link the bridge: `nm out/demo-linux-*/demo | grep atspi` prints nothing.

## 2. The D-Bus suite

```sh
cmake -S dil/support/test/dbus -B build/dbus-test -G Ninja
cmake --build build/dbus-test && ctest --test-dir build/dbus-test --output-on-failure
```

Expect the suite to pass as before, with the new `a_tree_answers_for_every_path_under_it`.

## 3. The smoke driver

```sh
sudo apt install python3-gi gir1.2-atspi-2.0
tools/linux/atspi-smoke.py --app blank-ax        # finds the app, prints the tree, clicks "Tap me"
tools/linux/atspi-smoke.py --exe <rdil's out>/blank-linux-x86_64/blank     # an rdil build
```

Every line should say PASS. What each failure points at:

| FAIL | look at |
| --- | --- |
| the app is on the accessibility bus | the app's log for a line starting `accessibility:`. No accessibility bus in the session? `busctl --user call org.a11y.Bus /org/a11y/bus org.a11y.Bus GetAddress` should print an address |
| its one child is a frame / the frame holds the tree | `Accessible.GetChildren`, `GetRole`; whether `dispatch()` asked for a frame after the first question (the tree is published from the next frame) |
| a node named ... / it is a push button | the names and roles: compare with `--dump-a11y` in the preview |
| it offers "click" | `Action`'s `NActions` and `GetName` |
| the frame finds it at its centre | `Component.GetExtents` and `GetAccessibleAtPoint`: on X11 in pixels from the screen's corner, on Wayland in logical pixels from the window's |
| "..." is in the tree after it | the tap's path: `take_taps()` into `win->in.changes`, and the `ChildrenChanged` and `PropertyChange` events |

`busctl --address="$(busctl --user call org.a11y.Bus /org/a11y/bus org.a11y.Bus GetAddress | cut -d'"' -f2)" tree`
shows the objects without libatspi; `dbus-monitor --address <that address>` shows the events as they are sent.

## 4. Orca, by ear

Run on GNOME (Wayland) and on an X11 session; start Orca with `Super+Alt+S` (or `orca`), then the app.

- [ ] Orca says the window's title when the app comes to the front, and again after switching away and back.
- [ ] Tab moves through the controls and each is read with its role: "Tap me, button".
- [ ] A check box and a switch say their state, and say the new one when Space toggles them.
- [ ] A slider is read with its value (the description), and again after an arrow key moves it.
- [ ] Opening a menu, a combo box's list and a dialog: the first row or control inside is read; closing one
      goes back to the control that opened it. With a modal dialog up, Orca's flat review does not reach the page
      behind it.
- [ ] A toast is spoken when it appears, without the focus moving (Orca 45 or later: older ones ignore
      announcements).
- [ ] Orca's "click" on a button (`Orca+KP_Divide`, or Accerciser's Interface Viewer > Action) presses it.
- [ ] Start Orca *after* the app: within a second of Orca asking, the tree is there (`names_wanted` turned on).
- [ ] Quit Orca, leave the app running: the app goes back to drawing nothing while idle (`DIL_FRAMES=1` logs each frame built).
- [ ] An app built without `ACCESSIBILITY` is silent, and opens no second D-Bus connection
      (`ss -xp | grep <pid>` shows one bus socket, not two).

Known and expected:

- Only the main window is described: a `Window` element's own window, and a popup shown in a window of its own,
  are read as part of the main window's tree where the tree holds them, at the main window's coordinates.
- An editor's text is not read back letter by letter: the tree has no Text interface.
- An Orca before 46 on X11 does not hear its own key commands while a DIL window has the keyboard (key events
  are not forwarded to the registry).

## 5. What to send back

The build's first error if there is one; the smoke driver's output; and for each unticked box above, what Orca
said instead. `ORCA_DEBUG`'s log (`orca --debug-file=/tmp/orca.log`) names every event it received and what it
did with it.
