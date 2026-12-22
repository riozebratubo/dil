# Debugging a layout bug, step by step

A worked example: an app's **Add a library** dialog in a landscape phone
(2026-10-18). Every command below was run to find and fix it, in the order it
was run. The same steps fit most "it draws in the wrong place / overflows /
overlaps" bugs in a DIL app.

The symptom, on the phone (Xiaomi, `<serial>`, 2400x1080, 440 dpi):

- the fields ran on below the dialog's bottom edge, over the bottom bar;
- the Cancel / Next buttons were drawn on top of the Password field.

The cause turned out to be in **dilc**, not in the app: `dlg.height`, read
inside a Dialog's own binding, compiled to the dialog's *content* height
instead of the height the app gave it. The ScrollView sized from it became as
tall as everything it held (6312 dp), so it had nothing to scroll, and it
clipped nothing.

Contents:

1. [See it on the device](#1-see-it-on-the-device)
2. [See it on the desktop preview](#2-see-it-on-the-desktop-preview)
3. [Measure the elements](#3-measure-the-elements)
4. [Rule out the paint cache](#4-rule-out-the-paint-cache)
5. [Read the generated C++](#5-read-the-generated-c)
6. [Find the dilc code that wrote it](#6-find-the-dilc-code-that-wrote-it)
7. [Fix dilc and rebuild](#7-fix-dilc-and-rebuild)
8. [Check what else the fix changes](#8-check-what-else-the-fix-changes)
9. [Write a regression test that fails without the fix](#9-write-a-regression-test-that-fails-without-the-fix)
10. [Back to the device](#10-back-to-the-device)
11. [Run the suites the change touches](#11-run-the-suites-the-change-touches)
12. [A second example: memory, with a profiler](#12-a-second-example-memory-with-a-profiler)
13. [Cheat sheet](#13-cheat-sheet)

All commands run from the repo root. PowerShell unless
it says Git Bash.

---

## 1. See it on the device

### 1.1 Build and install a test copy

An app is never installed over the real `org.example.app`; a copy with
another app id is. The script copies the app to
`an app's files`, turns on the `dil2` variant (app id
`org.example.app`), builds, installs and starts it (a script kept with the app):

```powershell
an app's files -Install     # from the app's folder
```

For an app you *can* install over, `build.ps1` does it directly:

```powershell
.\build.ps1 -Project <app folder> -Install -Serial <serial>
```

### 1.2 Drive it with adb

The phone has to be awake. Then taps go in **screen pixels** of the phone
(2400x1080 in landscape):

```bash
adb -s <serial> shell input keyevent KEYCODE_WAKEUP
adb -s <serial> shell input tap 944 1000        # the Libraries tab
adb -s <serial> shell input tap 1252 778        # "Add a library"
adb -s <serial> shell input text "192.0.2.10" # types into the focused field
adb -s <serial> shell input keyevent KEYCODE_BACK # hides the keyboard
```

### 1.3 Take a screenshot

```bash
adb -s <serial> exec-out screencap -p > build/qry-entities/phone/rl-wiz1.png
```

Open the PNG to look at it. A screenshot that comes back **all black** means the
screen went to sleep: check with
`adb shell dumpsys power | grep mWakefulness` (`Dozing` = asleep) and wake it.

**Coordinates.** To tap something you see in a screenshot, take its pixel
position in the *full-size* PNG. If an image viewer shows it scaled, multiply
back (a 2400-wide PNG shown 2000 wide: × 1.2).

### 1.4 Logs and memory while it runs

```bash
pid=$(adb -s <serial> shell pidof org.example.app)
adb -s <serial> logcat -d | grep " $pid " | grep -E " [EWF] "      # errors and warnings
adb -s <serial> shell "grep VmRSS /proc/$pid/status"               # memory in use
```

Note the quotes around the `adb shell "..."` command: without them the `|` and
`$pid` are run by Git Bash on the PC, not on the phone.

---

## 2. See it on the desktop preview

The phone is slow to iterate on. The **preview** (`dil-preview.exe`) runs the
same UI on Windows, pretending to be a phone, and takes the same taps from the
command line. Get the bug there first.

### 2.1 Build the preview of the app

Every app build dir has a `preview` target. It recompiles the `.dil` files with
`build\dilc\bin\dilc.exe` (the one you rebuild in step 7):

```powershell
$cmakeDir = Get-ChildItem "$env:LOCALAPPDATA\Android\Sdk\cmake" -Directory |
    Sort-Object { [version]($_.Name -replace '[^0-9.].*$', '') } |
    Select-Object -Last 1 -ExpandProperty FullName
& "$cmakeDir\bin\cmake.exe" --build an app's files --target preview
```

The exe is `an app's files`.

### 2.2 Pick the component and the device

```powershell
$B = 'an app's files'
& $B --list
```

`--list` prints every component compiled in (the **first one is the default**,
which for an app is `MainToolBar`, not the app) and the device presets:

```
  0  moto g86 5G              1220 x 2712 @ 450 dpi
  1  generic phone            1080 x 2400 @ 420 dpi
  ...
```

So the app in a landscape phone is `Main --device 1 --landscape`.

### 2.3 Tap through to the bug and take a shot

```powershell
$O = 'build\qry-entities\phone'
& $B Main --device 1 --landscape --no-watch --no-font-pull --zoom 0.5 `
     --tap 300,344 --wait 600 --tap 1456,842 --wait 1500 --frames 120 `
     --shot "$O\pv-3.bmp"
python -c "from PIL import Image; Image.open(r'$O\pv-3.bmp').save(r'$O\pv-3.png')"
```

What each option does:

| option | why |
|---|---|
| `Main` | the component to show |
| `--device 1 --landscape` | the screen to pretend to be |
| `--no-watch` | do not wait for edits; exit after the shot |
| `--no-font-pull` | do not try to fetch the phone's fonts over adb |
| `--zoom 0.5` | the window, and the shot, at half the device's pixels |
| `--tap x,y` | a finger tap, in **device pixels** (not shot pixels) |
| `--wait ms` | let a page change or a popup open before the next tap |
| `--frames 120` | frames to draw before the shot; a popup needs some to open |
| `--shot file.bmp` | save the screen and exit |

With `--zoom 0.5` a point at (150, 172) in the shot is device pixel
(300, 344). Take one shot with no taps first, find the next thing to tap in it,
add the tap, shoot again. That is how the two taps above were found.

**Got nothing?** The first try showed no dialog at all: `--frames 30` was too few
for it to open. More frames, and a longer `--wait` after the tap that opens it.

The preview showed the same bug as the phone: Cancel/Next over the Password
row, and the fields running to the bottom edge.

---

## 3. Measure the elements

A screenshot shows *that* something is wrong. Numbers show *what*.

### 3.1 The accessibility dump: every element's box in dp

```powershell
& $B Main --device 1 --landscape --no-watch --no-font-pull --zoom 0.5 `
     --tap 300,344 --wait 600 --tap 1456,842 --wait 1500 --frames 120 `
     --shot "$O\pv-4.bmp" --dump-a11y "$O\pv-4-a11y.txt"
Get-Content "$O\pv-4-a11y.txt"
```

```
# depth role x y w h (dp) name
0 StaticText 156.3 21.1 620.0 59.0 Add a library
0 EditableText 180.3 104.1 572.0 56.0 Name
0 EditableText 180.3 314.0 256.8 56.0 User name
0 StaticText 180.3 382.0 572.0 27.4 Leave both empty if ...
0 Button 629.0 348.6 67.3 52.0 Cancel
0 Button 704.3 348.6 64.0 52.0 Next
```

Read it like this: the buttons start at y = 348.6, but the User name field ends
at 314 + 56 = 370, and the hint text at 409. So the content really does run
**past the top of the buttons**: the boxes overlap, it is not just a drawing
problem.

### 3.2 Making an element show up in the dump

Only elements with an accessible role are in the dump; the ScrollView wasn't.
So give it one, **temporarily**, in the app's `.dil`:

```dil
contentItem: ScrollView
{
    Accessible.role: Accessible.StaticText   // PROBE -- remove after
    Accessible.name: "PROBE-SV"
    ...
```

(`Accessible.Pane` is refused: dilc lists the roles it takes in the error.)
Rebuild the preview (2.1), run the dump again:

```
0 StaticText 180.3 96.1 572.0 6312.5 PROBE-SV
```

**6312.5 dp tall.** The ScrollView is meant to be the room between the title
and the buttons (about 236 dp). It is the full height of everything inside it,
so it scrolls nothing and clips nothing. That is the bug; now find out why.
Remove the probe lines afterwards.

---

## 4. Rule out the paint cache

DIL keeps recordings of drawn subtrees (the paint cache). When a picture looks
stale or wrong, check it is not the cache before anything else. Same run, with
`--no-paint-cache`:

```powershell
& $B Main --device 1 --landscape --no-watch --no-font-pull --no-paint-cache --zoom 0.5 `
     --tap 300,344 --wait 600 --tap 1456,842 --wait 1500 --frames 120 --shot "$O\pv-5.bmp"
```

Same picture, so the cache is not it. Other switches worth knowing:

| switch | checks |
|---|---|
| `--no-paint-cache` | every subtree painted fresh each frame |
| `--no-dynamic-paint-cache` | only the static (dilc-proved) caches |
| `--check-paint` | paints each replay fresh too and reports any difference |
| `--check-layout` | lays out from scratch too and reports any difference |
| `--no-incremental-layout` | full layout every pass |

If one of these makes the bug go away, the bug is in that machinery, not in
the app.

---

## 5. Read the generated C++

dilc turns each `.dil` into C++. When a size is wrong, read **what the binding
compiled to**. The preview's generated files are in
`an app's files`:

```powershell
$f = 'an app's files'
Select-String -Path $f -Pattern 'n3_.h_off = |n_dialog_.root\(\).h_off ='
```

Before the fix:

```cpp
n_dialog_.root().h_off = (dil::min_of((float)((dil::screen::metrics().height - Style::space5())),
                                      (float)(680.0f))) * c.scale;
...
n3_.h_off = (((n_dialog_.root().implicit_size(c).h / c.scale) - n_dialog_.implicitHeaderHeight()
             - n_dialog_.implicitFooterHeight() - n_dialog_.topPadding() - n_dialog_.padding())) * c.scale;
```

How to read it:

- `n_dialog_` is the element with `id: dialog`; `n3_` is the third unnamed
  element (here the ScrollView). `.root()` is an instance's root item.
- `h_off` / `w_off` hold a written height / width, in **pixels** (`* c.scale`
  turns dp into px; `/ c.scale` back).
- `frame` is where layout actually put the item (px).
- `implicit_size(c)` is what the item's **content** measures to.

So the app's `height: Math.min(Screen.height - 32, 680)` went into `h_off`
correctly, but the ScrollView's `dlg.height` was read as
`implicit_size(c).h`, the dialog's content height. That content includes the
ScrollView, so the ScrollView's height fed on itself.

Two more things in the generated file help:

- the `kM...` lines with comments name each dependency
  (`// Screen.height, from the host`);
- `dirty_.test(..._B25_n_dialog_height)` shows when a binding is re-evaluated.

---

## 6. Find the dilc code that wrote it

Search the compiler for the text you saw generated:

```bash
grep -n "implicit_size(c)" dil/compiler/*.cpp
# dil/compiler/dil_emit.cpp:1236:  case Ref::Implicit: return "(" + ... + ".implicit_size(c)." ...
```

The emitter writes whatever "Ref" the semantic pass chose. Find who chooses
`Ref::Implicit`:

```bash
grep -n "Ref::Implicit\|Ref::BoundSize" dil/compiler/dil_sema.cpp
```

That leads to `size_as_property()` in `dil_sema.cpp`, which decides how
`x.width` / `x.height` is read, following the rules: `'b'` = the value of
its own binding, `'i'` = its implicit size, `0` = what layout made of it. The
first lines were:

```cpp
// A popup is as big as it says it is, open or not ...
if (el.overlay)
    return el.instance_of ? 'i' : 0;
```

Every popup instance (Dialog, Menu, Popup) answered with its implicit size,
**even when the app gave it a height**. A popup's `height` is the one
it was given.

---

## 7. Fix dilc and rebuild

The fix (in `size_as_property`): a popup instance with a written width/height
answers `'b'`, the written value. A Window keeps its old answer, because the
user can resize a Window and then neither value is right.

Then a second case showed up on the phone: with the keyboard open, the popup is
**fitted** to the room above the keyboard, which is smaller than the written
height. `dialog.height` is the fitted height then. So the emitter reads a
popup's laid-out `frame` once it has one, and the written value until then
(`dil_emit.cpp`, `case Ref::BoundSize`). The binding is also told to re-run
when that frame changes (`geo_reads` in `dil_sema.cpp`).

Rebuild dilc (Visual Studio's cmake):

```powershell
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
$cm = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
& $cm --build build\dilc\build --config Release
```

It writes `build\dilc\bin\dilc.exe`, which every app build and the preview use
(check with `grep DILC_EXE an app's files`).

Rebuild the preview (2.1) and look at the generated line again:

```cpp
n3_.h_off = ((((n_dialog_.root().frame.h > 0.0f ? n_dialog_.root().frame.h
                                                : n_dialog_.root().h_off) / c.scale)
             - n_dialog_.implicitHeaderHeight() - ...)) * c.scale;
```

Shoot it again (2.3): the fields now stop above the buttons, with a scroll bar.

---

## 8. Check what else the fix changes

A dilc change can change every app. `gen_diff.py` runs every dilc command of
every configured app build with two dilcs, the committed one (built in the
worktree `build\qry-entities\head`) and the new one, and compares the output:

```bash
python tests/qry-entities/gen_diff.py                  # everything, ~5 minutes
python tests/qry-entities/gen_diff.py --only an app,winprobe
```

```
total 6258: identical 6233, differ 9, ...
an app: .../library_edit_dialog.dil: library_edit_dialog.dil.cpp differs
an app: .../about_page.dil: about_page.dil.cpp differs
...
```

Open each difference and make sure it is the change you meant:

```bash
d=an app's files
diff $d/base/about_page.dil.cpp $d/new/about_page.dil.cpp | grep -E "^[<>]" | grep -v "kM\|#line"
```

That is how the Window case was found: `samples/winprobe` showed a resizable
Window's size changing meaning, so Windows were left out of the fix, and the
diff run again until only the intended files differed.

---

## 9. Write a regression test that fails without the fix

A test that passes both before and after the fix proves nothing. The test here
is a small `.dil` that mimics the app, plus a C++ test driving it with
`dil::test::Screen`:

- `dialog-probe.dil`: a Dialog `height: root.dlgHeight`, its `contentItem` a
  ScrollView sized from `dlg.height` less the title and buttons, holding 12
  rows;
- `dialog_probe_dtest.cpp`: opens it and checks the ScrollView's height.

Build and run with the generic runner (it compiles the `.dil` and the shipped
controls with dilc, links the runtime with `cl`, runs):

```powershell
.\tests\regress\dtest-run.ps1 -Dir an app's files -Dil dialog-probe.dil -Cpp dialog_probe_dtest.cpp
```

Then run the **same test with the old dilc**, through the `DILC` variable:

```powershell
$env:DILC = (Resolve-Path build\qry-entities\head\build\dilc-host\dilc.exe).Path
.\tests\regress\dtest-run.ps1 -Dir an app's files -Dil dialog-probe.dil -Cpp dialog_probe_dtest.cpp
Remove-Item Env:DILC
```

The first version of the test only checked "the height is between 50 and 300"
and **passed with the old dilc too**: in the small probe the wrong value
happened to land in range. So the check was made exact (the dialog's height
less its header, footer and paddings), and then it failed with the old dilc
(`h 110, want 142`) and passed with the new one. For the keyboard case the
second test gives the dialog more height than the screen has and checks the
ScrollView ends above the buttons. To show that test depends on the frame read,
that part of the emitter was switched off for one run (`if (false && ...`):
it failed (`bottom 524, buttons at 324`), then was restored.

Useful things in a dtest (`dil/test/dil_test_screen.h`):

| call | does |
|---|---|
| `Screen<ui::X> s(opts)` | builds component `X` on a fake screen |
| `s->set_prop(v)`, `s->dlg()` | the component's setters and named elements |
| `s.call(&ui::X::fn_show)` | calls a `.dil` function (they take a `Ctx`) |
| `s.frame()`, `s.frames(n)`, `s.settle()` | run frames |
| `s.advance(ms)` | run the clock forward (animations) |
| `s.find("#id").item()->frame` | an element's laid-out box, in px |
| `s.grab("#id")` | its pixels, as a Bitmap |

---

## 10. Back to the device

Rebuild and install the test copy (1.1), and walk the same steps (1.2). On the
phone this also showed the keyboard case from step 7, which the desktop
preview cannot show:

```bash
adb -s <serial> shell input tap 1200 336    # focus Name: the keyboard opens
adb -s <serial> exec-out screencap -p > rl-wiz5.png
```

Finally do the real job end to end: a read-only calibre server on the PC
(no `--enable-local-write`, no accounts: calibre serves it read-only),

```bash
"/c/Program Files/Calibre2/calibre-server.exe" --port 8080 /path/to/library
```

then Name, Address `192.0.2.10`, Next, Save, Sync: 287 books, library
page, a book's detail page. Stop the server afterwards.

---

## 11. Run the suites the change touches

Not the full sweep, only what the change can reach:

```powershell
.\<app folder>\tests\run-tests.ps1             # the app's own suites
.\tests\runtime-platform\paint-cache-dtest.ps1           # runtime paint cache
```

and the probes written in step 9.

---

## 12. A second example: memory, with a profiler

Earlier the same day an app was killed on the phone about 2 s after
starting: memory went from 150 MB to 3.4 GB. That kind of bug is found
differently.

**Watch it grow.** Sample memory as it starts:

```bash
A="adb -s <serial>"; P=org.example.app
$A shell am force-stop $P
$A shell monkey -p $P -c android.intent.category.LAUNCHER 1
for i in $(seq 1 12); do sleep 0.5; pid=$($A shell pidof $P); [ -z "$pid" ] && break
  $A shell "grep VmRSS /proc/$pid/status"; done
$A logcat -d | grep "lowmemorykiller: Kill '$P'"      # who killed it, and how big it was
```

**Profile it.** A release APK can't be profiled. Build a debuggable one into
its own folder; it installs over the release one and keeps the app's data:

```powershell
.\build.ps1 -Project <app folder> -Debug -OutDir build\qry-entities\phone\dbg
adb -s <serial> install -r an app's files
```

Start the app, and while memory climbs record 4 s of CPU samples with call
stacks:

```bash
adb -s <serial> shell "simpleperf record --app org.example.app --call-graph fp --duration 4 -f 1000 -o /data/local/tmp/pr.data"
MSYS_NO_PATHCONV=1 adb -s <serial> pull /data/local/tmp/pr.data build/qry-entities/phone/pr.data
```

(`MSYS_NO_PATHCONV=1` stops Git Bash rewriting `/data/...` into a Windows
path.)

Symbolize on the PC with the NDK's simpleperf. It wants the library at the
same path it had on the phone (the report's warning prints it), so copy the
unstripped `libmain.so` from `...-debug-symbols` there:

```bash
cd build/qry-entities/phone
D="symfs/data/app/<the path in the warning>/lib/arm64"; mkdir -p "$D"
cp an app's files "$D/"
SP="$LOCALAPPDATA/Android/Sdk/ndk/27.0.12077973/simpleperf/bin/windows/x86_64/simpleperf.exe"
"$SP" report -i pr.data --symfs symfs --sort tid,comm                 # which thread is busy
"$SP" report -i pr.data --symfs symfs --tids <tid> --sort symbol --children --percent-limit 3
```

The answer was on one line: 99 % of the UI thread in
`dil::PaintCacheOps::note_watch_list`, inside `vector::insert`. Each paint-cache
recording copied its list of watched items into **every** recording still open
around it, and those had noted each item themselves as well: twice per level of
nesting, 2^depth entries. The fix: note only into the innermost recording and
hand the list outwards when it ends (`dil/runtime/dil.cpp`). The regression test
(`watch-probe.dil` + `watch_probe_dtest.cpp`) nests 16 cached containers over
one TextInput and checks the new `paint_cache_counters().watch_max`: 32768 with
the old code, 1 with the fix.

---

## 13. Cheat sheet

| I want to... | command |
|---|---|
| install a test copy of the app | the app's own script (`an app's files -Install`) |
| install another app | `.\build.ps1 -Project <app folder> -Install -Serial <serial>` |
| a Windows build | `.\build.ps1 -Project <app folder> -Platform windows` |
| a debuggable APK | `.\build.ps1 -Project ... -Debug -OutDir <dir>` |
| tap / type on the phone | `adb shell input tap X Y` / `input text "..."` |
| phone screenshot | `adb exec-out screencap -p > shot.png` |
| phone memory | `adb shell "grep VmRSS /proc/<pid>/status"` |
| Windows window shot | `.\tools\window-shot.ps1 -Process <exe name> -Out shot.png` |
| build the preview | `cmake --build build\arm64-v8a-<app> --target preview` (SDK cmake) |
| list components, devices | `dil-preview.exe --list` |
| reproduce in the preview | `dil-preview.exe Main --device 1 --landscape --tap x,y --wait ms --frames n --shot f.bmp` |
| element boxes | `... --dump-a11y boxes.txt` (add `Accessible.role/name` to see one) |
| rule out the cache | `... --no-paint-cache` / `--check-paint` / `--check-layout` |
| generated C++ | `build\arm64-v8a-<app>\dil-preview\build\gen\<file>.dil.cpp` |
| rebuild dilc | VS `cmake --build build\dilc\build --config Release` |
| a regression test | `.\tests\regress\dtest-run.ps1 -Dir <dir> -Dil x.dil -Cpp x_dtest.cpp` |
| the same test, old dilc | `$env:DILC = '...\head\build\dilc-host\dilc.exe'` then the line above |
| CPU profile on the phone | `simpleperf record --app <id> --call-graph fp ...` (debuggable APK) |
