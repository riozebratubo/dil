# 24. Starting programs: Process and dil::process

**Module:** `dil/process` — start another program, feed it input, read what
it prints, and learn how it ended. **Switch it on:** `PROCESS` in
`dil_app()`. Desktop only (Windows, Linux, macOS): phones do not let apps
start programs.

A developer tool that runs `git` or `adb`, a front end for a command-line
converter, a launcher: each starts programs and shows their output.

## Before you start

```cmake
dil_app(... PROCESS)
```

Without the word, a desktop build that uses it fails to link (with an
undefined `dil::process::Process::start`).

## From a screen: the Process element

```dil
Devices : ColumnLayout {
    property string output: ""
    property string status: ""

    Process {
        id: adb
        onStandardOutputReceived: { output += data }
        onFinished: { status = exitCode == 0 ? "done" : "adb failed ({exitCode})" }
        onErrorOccurred: { status = message }
    }

    Button {
        text: adb.running ? "Running…" : "List devices"
        enabled: !adb.running
        onClicked: {
            output = ""
            adb.startWith("adb", ["devices", "-l"])
        }
    }
    Label { text: status }
    TextArea { Layout.fillWidth: true; Layout.fillHeight: true; readOnly: true; text: output }
}
```

- `startWith(program, arguments)` starts it. The program is a full path or a
  name found on the `PATH`.
- Output arrives in pieces, in `onStandardOutputReceived` (`data`). A line can
  be split between two pieces, so add them up as here.
- `onFinished` runs last, after all the output, with `exitCode` (0 usually
  means success).
- `write(text)` sends it input; `closeWriteChannel()` says there is no more;
  `kill()` stops it.
- When the screen that holds the `Process` goes away, the program is stopped.

## From C++

```cpp
#include "dil/process/dil_process.h"

dil::process::Process g_git;          // keep it: when the last copy goes, the program is stopped

void git_status(const std::string& repo)
{
    dil::process::Options o;
    o.program = "git";
    o.args    = { "status", "--short" };
    o.cwd     = repo;                  // where it runs
    g_git = dil::process::Process::start(o);
    if (!g_git.valid())
    {
        show_error(g_git.error());
        return;
    }
    g_git.on_stdout([](const std::string& chunk) { append_output(chunk); });
    g_git.on_exit([](int code) { finished(code); });
}
```

Every callback runs on the frame thread, so it can change the screen.
`o.env` adds or removes environment variables; `o.merge_stderr` puts error
output in the same stream as normal output.

## Safety notes

- Pass arguments as a **list**, never as one string glued together from user
  input: a list cannot be tricked into running something else.
- By default a started program also dies if your app crashes (on Windows and
  Linux), so nothing is left running behind.

## Going further

- [Starting programs reference](../../dil/README.md#starting-programs-process-and-dilprocess)
- `dil/process/test` — its tests

## Next

[25. Layouts from data](25-layouts-from-data.md)
