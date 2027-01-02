# DIL — Declarative Interface Library

DIL is a cross-platform UI framework for C++. You write screens in `.dil`, a small
declarative language, and DIL's compiler turns them into plain C++ when the app is built.
The same app folder builds a native app for **Android, Windows, Linux, macOS and iOS**.

- **Compiled, not interpreted.** Bindings, layouts, states and animations become C++.
  No interpreter, virtual machine or web view ships with the app.
- **Its own renderer.** DIL draws every control itself, on OpenGL ES, Direct3D 11, OpenGL,
  Vulkan or Metal, in the style you choose.
- **Small.** An app links only the features it uses.
- **Idle means idle.** A frame is drawn when something on the screen changes. An idle
  screen draws nothing.
- **More than UI.** Networking, SQLite, audio, video, Bluetooth, notifications, documents
  and other modules come with it, each linked only into an app that uses it.

| `material` | `fluent` | `cupertino` |
| --- | --- | --- |
| ![Buttons in the material style](docs/dil_controls/images/buttons-material.png) | ![Buttons in the fluent style](docs/dil_controls/images/buttons-fluent.png) | ![Buttons in the cupertino style](docs/dil_controls/images/buttons-cupertino.png) |

DIL has a sibling, **rdil**: the same language and controls, with apps written in Rust.

## A first look

```dil
Counter : Item {
    id: app

    property int taps: 0

    ApplicationWindow {
        anchors.fill: parent

        header: ToolBar {
            Label { stretch: 1; text: "Counter" }
        }

        Button {
            anchors.centerIn: parent
            highlighted: true
            text: app.taps == 0 ? "Tap me" : "Tapped {app.taps} times"
            onClicked: { app.taps += 1 }
        }
    }
}
```

The C++ that runs it is the same on every platform:

```cpp
#include "dil/app/dil_app.h"
#include "counter.dil.h"

int dil_main(dil::Application& app)
{
    return app.run<ui::Counter>();
}
```

So is the build file:

```cmake
cmake_minimum_required(VERSION 3.22)
project(counter VERSION 1.0.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/counter.dil)
```

`dilc`, the compiler, works out what each binding depends on ahead of time. Writing a
property marks what it affects with one bitmask, and only that is computed again.

## Platforms

| | Android | Windows | Linux | macOS | iOS / iPadOS |
| --- | --- | --- | --- | --- | --- |
| runs on | 7.0 (API 24) or later | 10 and 11, x64 | glibc 2.31 or later, x86_64 and aarch64 | 12 or later, Intel and Apple silicon | 16 or later |
| draws with | OpenGL ES 3 | Direct3D 11; OpenGL optional | OpenGL or OpenGL ES; Vulkan optional | Metal, else OpenGL | Metal, else OpenGL ES (simulators) |
| window | `NativeActivity` | Win32 | Wayland, else X11 | AppKit | UIKit |
| you get | `.apk`, `.aab` | a folder with the `.exe` | a folder and an `.AppImage` | a universal `.app`, zipped | `.app`; `.ipa` for a device |
| built on | Windows, Linux, macOS | Windows | Linux | macOS | macOS |
| state | tested on phones | tested | works; some desktop services need more testing | works; parts need more testing | works; parts need more testing |

Not every service exists on every platform: Windows and Linux have no push messages, for
example. [Targets](docs/TARGETS.md) explains how the five differ.

## Getting started

**1. Set up the machine.** One script installs what the builds need. Add `-DryRun` or
`--dry-run` to see what it would do first.

| | |
| --- | --- |
| Windows | `.\install-deps-windows.ps1` |
| Linux (Debian, Ubuntu) | `./install-deps-linux.sh` |
| macOS (with Homebrew) | `./install-deps-macos.sh` |

iOS builds also need the full Xcode. To install everything by hand, see
[Setting up a build machine](docs/BUILD_ENVIRONMENT.md).

**2. Build and run a sample.** An app is always named by its folder.

On Windows, in PowerShell:

```powershell
.\build.ps1 samples\demo -Platform windows -Run     # a Windows program
.\build.ps1 samples\demo -Install                   # an APK, installed on the attached phone
```

On Linux and macOS:

```sh
./build.sh --platform linux --run samples/demo      # on Linux
./build.sh --platform macos --run samples/demo      # on a Mac
./build.sh --platform ios   --run samples/demo      # on a Mac, in the iPhone simulator
./build.sh --install samples/demo                   # an APK, installed on the attached phone
```

Android is the default platform, and results go to `out/`. An Android build signs with
`keys/debug.keystore`, which each machine makes for itself: set `DIL_MAKE_DEBUG_KEY=1` for
the first build and it is created for you.

**3. Try the desktop preview.** It shows an app's screens in a simulated phone on your
desktop and reloads them when you save a `.dil`.

```powershell
.\tools\preview.ps1 -Project samples\demo           # Windows
```

```sh
tools/preview.sh --project samples/demo             # Linux and macOS
```

Every build option is in [BUILD.md](BUILD.md) for Windows, and in `./build.sh --help` for
Linux and macOS.

## Your own app

The [`dil` tool](dil/cli/README.md) starts one, for every platform, with its build scripts:

```powershell
.\update-dil-cli.ps1                          # builds the tool (./update-dil-cli.sh on Linux and macOS)
.\dil.exe --create ..\myapp                  # --add-db for a SQLite database
.\dil.exe --create ..\myapp --from-skeleton  # with settings, themes and a database
```

Or by hand: copy [`samples/blank`](samples/blank), then rename `blank.dil`, the component inside it, and
the name and id in each platform's manifest. [Creating an app](docs/CREATING_AN_APP.md)
goes from there to a finished app, one step at a time.

An app can live in a repository of its own. Copy [`find-dil.cmake`](find-dil.cmake) beside
it and include that instead of `dil/CMakeLists.txt`:
["Which DIL builds an app"](BUILD.md#which-dil-builds-an-app) shows how. The app's
`Manifest.json` can also name the DIL version it is built with, such as `"dil": "1.0"`. A
version is a git tag of this repository, installed the first time a build asks for it; see
[DIL versions](DIL_VERSIONS.md).

## What is in it

**Interface**

- Controls: buttons, text editing, sliders, pickers, dialogs, menus, navigation, lists,
  tables and more, in [eight styles](docs/dil_controls/01-styles-and-theme.md): `material`
  (the default), `material2`, `materialp`, `materialyou`, `fluent`, `cupertino`, `neu` and `simple`
- Shapes, a canvas, layers, effects and shaders; animations, springs, states and gestures
- Models and views that create only the rows on screen
- Right-to-left text, shaping, emoji, hyphenation, translations and locale-aware dates
- Screen readers: TalkBack on Android, UI Automation on Windows, VoiceOver on macOS and iOS,
  AT-SPI (Orca) on Linux
- Several windows, menus and a system tray icon on the desktop

**Modules**

| | |
| --- | --- |
| `dil::net` | HTTP, WebSocket, TCP and UDP. A `.req` file declares requests, and the compiler checks them |
| `dil::sql` | SQLite. A `.qry` file declares queries, and the compiler checks them |
| `dil::json`, `dil::xml`, `dil::zip` | reading and writing data; the XML part reads only |
| `dil::doc` | HTML and CSS laid out in pages; PDF through PDFium |
| `dil::audio`, `dil::video` | playing, recording, mixing and encoding sound; playing video |
| `dil::bt` | Bluetooth Low Energy, and Classic serial where the platform allows it |
| `dil::notify`, `dil::work`, `dil::push`, `dil::alarm` | notifications, background work, push messages and alarms |
| `dil::crypto`, `dil::secret` | hashing, encryption, and secrets sealed by the platform's keystore |
| `dil::media`, `dil::files`, `dil::process`, `dil::tray` | the photo library, file tools, other programs, the system tray |
| `dil::dyn` | screens built at run time from JSON documents, for layouts a server sends |
| `dil::test` | unit tests, screen tests and picture comparisons |

Many modules are turned on by a word in `dil_app()`, such as `SQL` or `AUDIO`. Availability
differs by platform; the [reference](dil/README.md) says where each one works.

**Tools**

- `dilc` also formats, lints and serves editors (`--format`, `--lint`, `--lsp`)
- [DILdbg](dil/README.md#debugging), a debugger that steps through `.dil` files
- A [Zed extension](zed/README.md) with highlighting, completion and diagnostics
- `tools/size-report.ps1`, which shows where an Android app's bytes went

## Documentation

| | |
| --- | --- |
| [DIL for beginners](docs/beginners/README.md) | short guides, one per topic, that assume no DIL and little programming |
| [Creating an app](docs/CREATING_AN_APP.md) | from an empty folder to a tested, translated app |
| [Controls](docs/dil_controls/README.md) | every control and its options, with pictures in every style |
| [C++ for DIL](docs/CPP_FOR_DIL.md) | the C++ an app needs, and where it meets DIL |
| [All the guides](docs/README.md) | state, graphics, animation, accessibility, testing, performance, release and more |
| [The reference](dil/README.md) | the whole language, every element and every module |

## Samples

| | |
| --- | --- |
| [`blank`](samples/blank) | the template for a new app |
| [`appskeleton`](samples/appskeleton) | a fuller start: settings page, themes, SQLite, toasts |
| [`demo`](samples/demo) | a tour of the language and the controls |
| [`notes`](samples/notes) | a small notes app with no C++ of its own beyond `main.cpp` |
| [`habits`](samples/habits) | the app that Creating an app builds |
| [`controlsgallery`](samples/controlsgallery) | every control, in every style |
| [`fetch`](samples/fetch), [`api`](samples/api) | networking from C++, and with `.req` files |
| [`sql`](samples/sql), [`qry`](samples/qry) | SQLite from C++, and with `.qry` files |
| [`dashboard`](samples/dashboard) | screens built from JSON |
| [`targetsguide`](samples/targetsguide) | one app that uses what each platform offers |

There are more in [`samples/`](samples).

## The repository

```
dil/                 the framework: compiler, runtime, renderer, controls, hosts, modules
dil/README.md        the reference
docs/                the guides
samples/             example apps
tests/               the test suites
tools/               the preview script, platform build scripts, checks
zed/                 the Zed extension and the tree-sitter grammars
build.ps1, build.sh  build an app (build.bat for cmd)
deploy.bat, .sh      build an app, install it on a phone and start it
```

To run the tests, use `.\tests\dil-test.ps1` on Windows and `tests/dil-test.sh` on Linux and
macOS. [tests/README.md](tests/README.md) describes the suites.

## Licence

DIL is released under the [MIT License](LICENSE): use it in any app, open or closed, and
change it as you like. Keep its copyright and licence notice with what you ship, for example
on the app's licences screen.

The third-party code and data that DIL carries or downloads keep their own licences.
[`dil/third_party/NOTICE`](dil/third_party/NOTICE) lists them, with what an app that uses
each one has to ship. Most ask only for their notice. These ask for more, as the notice
explains:

- shine, the MP3 encoder (LGPL 2.0)
- FFmpeg, for video (LGPL 2.1, used as shared libraries)
- the Public Suffix List (MPL 2.0)
- the Hungarian and Latvian hyphenation patterns (MPL, LGPL or GPL)

The Zed extension and the grammars in `zed/` are also MIT, under their own manifests.
