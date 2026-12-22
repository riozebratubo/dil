# Checking dil::windows and popup windows on Linux and macOS

The 2026-10-27 work on DIL's windows was built and run on Windows only. The Linux and macOS parts were
written without being compiled. This is how to check them on those machines.

What changed on the desktop hosts, and where:

| What | Files |
| --- | --- |
| Owner and `independent` reach the window system | `dil/support/dil_desktop_host.h` (`ChildSpec::owner`, `independent`), `dil/support/dil_desktop_windows.cpp` (`win_open`) |
| Which window has the keyboard, for `Windows.active()`; menus close when the app loses it | `dil_desktop_windows.cpp` (`sync_active`), called from `dil/app/dil_app_linux.cpp` and `dil/app/dil_app_macos.mm` |
| A modal Window blocks presses and key presses in exactly the windows `dil::windows::blocked()` names | `dil_desktop_windows.cpp` (`input_blocked`, `feed_native_window`), `dil/support/dil_desktop_host.cpp` (`deliver_key`) |
| `rememberAs` saved at quit | `dil_app_linux.cpp`, `dil_app_macos.mm` (`dil::windows::save_all()`) |
| X11: popups as override-redirect windows, transient-for the owner | `dil/support/linux/dil_desktop_x11.cpp` (`create_popup`, `place_popup`, `work_area`, `X11Child::create_popup_window`) |
| Wayland: popups as `xdg_popup`s, parent = the owner, `raise()` through xdg-activation | `dil/support/linux/dil_desktop_wayland.cpp` (`WlChild::create_popup`, `place`, `raise`; `WaylandDisplay::popups`, `xdg_surface_of`, `work_area`), `dil/support/linux/dil_dl_libs.h` (`libdecor_frame_get_xdg_surface`, optional) |
| Popup windows cleared to nothing on Wayland | `dil_app_linux.cpp` (`draw_windows`) |
| Mac: a Window centred over its owner | `dil/support/macos/dil_desktop_cocoa.mm` (`create_child`) |

## 1. Build

```sh
git pull                                   # the work is in the working tree / your commit
tools/linux/build-linux.sh --project samples/multiwin --arch x86_64 --no-appimage    # Linux
tools/macos/build-macos.sh --project samples/multiwin --arch arm64 --no-zip         # macOS
```

A compile error in the files above is the first thing to report back. The parts most likely to need a
touch-up:

- `dil_desktop_wayland.cpp`: the generated protocol names (`xdg_popup_listener` with three entries,
  `xdg_activation_token_v1_*`, `XDG_POSITIONER_*`); check them against `build/.../dil_wl_protocols.h`. The
  listeners are free lambdas: anything private of `WaylandDisplay` they need goes through a `WlChild` method,
  as `on_raise_token()` and `on_popup_done()` do (`WlChild` is its friend).
- `dil_desktop_x11.cpp`: `host::PopupSpec` and `host::dismiss_popup_windows` are reached from the `lx`
  namespace.

## 2. Run the headless suite

```sh
tests/dil-test.sh --platform linux --suites tests/runtime-windows      # or --platform macos
```

Expect `windows_registry` to pass all 10 cases, as on Windows. Then run the whole `tests/dil-test.sh`. The
new `Item()` constructor and the change to `dil_created.cpp` reach every suite.

## 3. Drive multiwin by hand

Run `out/multiwin-linux-x86_64/multiwin` (X11: `DIL_BACKEND=x11`; Wayland: `DIL_BACKEND=wayland`), and
`out/multiwin-macos/MultiWin.app`. `DIL_LOG_WINDOWS=1` logs each popup window made.

Popups (the main point on Linux):

- [ ] The bottom combo box's list opens below the main window's bottom edge; the "Menu" at the right reaches
      past the right edge. On Wayland the compositor slides one that would leave the output back onto it.
- [ ] The tooltip ("Tooltip" button) shows; on Wayland a press passes through it.
- [ ] A press outside the menu, but inside a window of ours, closes it; so does Escape. Keys typed while a
      combo list is open go to the list.
- [ ] Switching to another app closes an open menu. On X11, so does moving the main window.
- [ ] Wayland: the menu has its shadow, and no square box round it. X11: no shadow (opaque window, expected).
- [ ] The tool window's own combo box opens in a window of its own over the tool window, at the tool window's scale.
- [ ] `DIL_INLINE_POPUPS=1` brings back the old in-window popups.

Windows (`Window` elements):

- [ ] "New document" twice: two windows titled "Document 1" and "Document 2", 320×200 dp, nothing of them
      drawn inside the main window. Their "Close" destroys them: the list at the bottom forgets them.
- [ ] "Inspector": independent. On X11 it has no WM_TRANSIENT_FOR (`xprop WM_TRANSIENT_FOR`). Quit with it moved
      and resized, start again, and press "Inspector": it comes back where it was (on Wayland only its size).
- [ ] Tool window, then its "Ask": "Belongs to the tool window" is transient for the tool window (X11:
      `xprop WM_TRANSIENT_FOR` names the tool window's id). While it is up, presses and keys in the main window,
      the tool window and the documents do nothing; the Inspector still works.
- [ ] Hiding the tool window ("Close" there) takes "Belongs to the tool window" down with it.
- [ ] The label "N up of M; keyboard: …" follows which window you click into, and says "another app" when you
      switch away.
- [ ] Clicking a name in the list at the bottom raises that window. On Wayland the compositor may refuse; GNOME
      shows "… is ready" instead.
- [ ] "Cascade" moves the documents (X11, macOS; Wayland cannot move windows).

macOS only:

- [ ] A Window opens centred over the window it belongs to (the tool window's "Ask" over the tool window), not
      the screen's centre. The Inspector opens at the screen's centre.

## 4. Report

For each failing box: what you saw, the log (`--log`, or the console with `DIL_LOG_WINDOWS=1`), and for a
compile error the first error lines. Nothing in this folder needs Linux or a Mac to keep running on Windows.

## macOS results (2026-10-27, Intel Mac VM, OpenGL fallback, 1x display)

Built clean (`--arch arm64` and `--arch x86_64`; this Mac is Intel, so the app was run as x86_64).
`windows_registry`: 10 of 10. Driven by hand with synthetic mouse and key events; every box above that applies
to the Mac passes after these fixes:

- `rememberAs` was never saved on ⌘Q or an AppleScript `quit`: Cocoa ends the process from
  `applicationShouldTerminate`, so `run_`'s `save_all()` was not reached. Now also in `should_quit`
  (`dil_app_macos.mm`).
- A Window's `x` and `y` were always 0 (and saved as 0): the Cocoa child never set `Window::x/y/has_pos`. Now
  set on create, move and resize (`note_position`, `dil_desktop_cocoa.mm`).
- A change a child window reported (its position) did not redraw the main window that reads it:
  `begin_region()` took the ask made by `prepare_native_window` as answered. `draw_windows` now keeps it.
  (The Linux loop has the same shape; not checked there.)
- A Window was not kept above the one it belongs to: clicking the main window hid the tool window, and a
  WindowModal "Ask", behind it. Now re-ordered above its owner whenever the owner becomes key (`keep_owned_above`).
- A blocked window's own close button, refused while the modal was up, was carried out when the modal closed.
  Now dropped (`prepare_native_window`, shared with Linux).

Not applicable on the Mac: `DIL_INLINE_POPUPS` (read by the X11 and Wayland hosts only), and "hiding the tool
window takes Ask down" can't be done from multiwin's UI while Ask blocks it (`windows_registry`'s
`ownership()` covers it).
