# 28. Debugging: logs, the inspector and DILdbg

**Modules:** `dil/debug` (formatters that show DIL values in Visual Studio,
LLDB and GDB), `dil/debugger` (DILdbg, DIL's own debugger) and `dil/preview`
(the live inspector).

Something is wrong: a value is not what you expected, a button does nothing,
the layout is off. From the quickest tool to the most thorough:

## 1. Print it

```dil
Debugging : Column {
    property int taps: 0
    Button {
        text: "Tap"
        onClicked: {
            taps += 1
            console.log("taps is now {taps}")
        }
    }
}
```

`console.log(...)` writes to the preview's console, and on Android to
`logcat`:

```powershell
adb logcat -s dil
```

## 2. Look at the screen while it runs: the inspector

The desktop preview has a side panel. It shows the element tree, every
property of the selected element (and lets you change it), the component's own
properties, the globals and the requests. Pointing at something on the screen
selects it. Saving a `.dil` file reloads the screen in place (**hot
reload**), keeping its state where possible.

Most layout problems are found here in seconds: select the element, look at
its real `x`, `y`, `width` and `height`. [Debugging a layout
bug](../debugging/DEBUGGING_A_LAYOUT_BUG.md) walks through one.

## 3. Step through it: DILdbg

DILdbg is a debugger for DIL apps, written in DIL. You set breakpoints on
**`.dil` lines** — a handler, a function, a binding — and step through your
DIL statement by statement, with the call stack and `self`'s properties shown
as DIL, not as generated C++.

Build it once:

```powershell
.\build.ps1 -Project dil\debugger -Platform windows     # -> out\debugger-win64\dildbg.exe
tools\dil-debugger\fetch_llvm.sh                         # the LLDB it drives (from Git Bash)
```

Then open your project:

```powershell
out\debugger-win64\dildbg.exe samples\hello
```

**Run** (F5) builds a debug build and starts it under the debugger. Click in
the margin to set a breakpoint; F10 steps over, F11 steps in, Shift+F11 steps
out. It can also debug the app on an Android phone.

## 4. In your IDE

A debug build (`.\build.ps1 samples\hello -Platform windows -Debug`, into
`out\hello-win64-debug\`) carries line information that points at the `.dil`
files, so Visual Studio, VS Code or any LLDB/GDB front end shows and stops on
`.dil` lines too. The formatters in `dil/debug` (`dil.natvis` for Visual
Studio, `dil_lldb.py` for LLDB) show DIL's colours, rectangles and lists
readably.

## When the build fails

dilc's messages give the file, the line, the column and what is wrong, often
with a "did you mean". Read the **first** one first: later errors are often
caused by it.

## Going further

- [Debugging reference](../../dil/README.md#debugging)
- [Debugging memory on Android](../debugging/DEBUGGING_MEMORY_ON_ANDROID.md)
- [Performance](../PERFORMANCE.md) — when the problem is "too slow"

## You made it

That is every DIL module. From here, the full guides go deeper:
[Creating an app](../CREATING_AN_APP.md) builds a complete app step by step,
and the [reference](../../dil/README.md) specifies everything.
