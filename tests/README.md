# tests

Every test suite, grouped by area. Each folder is a whole suite directory, so its probes, fixtures and generators sit beside the
scripts that use them. The repo's other suites stay where they are: `dil/test`,
`dil/*/test`, and the platform suites that go with their
build tooling (`tools/windows/windows-suite.ps1`, `tools/linux/net-tests`, `tools/linux/spirv-cases`,
`tools/macos/msl-cases`). `tools/docs-guides` keeps the guides' own material (step snapshots,
probes, picture scripts, example checkers); the guides' tests are in the `guide-*` folders here.

## Running

| What | How |
| --- | --- |
| Everything, Windows | `.\tests\dil-test.ps1` (`-Filter`, `-Suites`, `-Test`, `-Jobs`, `-Verbose`) |
| Everything, Linux / macOS / iOS simulator | `tests/dil-test.sh [--platform linux\|macos\|ios-sim]` |
| A device | `.\tests\dil-test.ps1 -Device -Serial <serial>` (`tests\dil-test-device.ps1`) |
| Every `// expect:` case, dilc alone, in under a minute | `python tests/expect-cases.py` (after a change to the compiler or a control, before the suites) |
| Compiler cases on Linux | `tools/linux/dilc-tests.sh` |
| One suite | run its `*-dtest.ps1` (or the generated `*-dtest.sh` port) directly |

`dil-test.ps1` runs the script suites it lists in `$ScriptSuites`, plus every CMake project
in the repo that calls `dil_add_test()`. `dil-test.sh` runs every `*-dtest.ps1` under `tests/`
and `dil/` through its bash port, plus the same CMake projects. Skip and known-failure tables
stay with the platform tooling: `tools/linux/dtest-*.txt`, `tools/macos/dtest-*.txt`, `tools/ios/dtest-*.txt`.

### How `dil-test.ps1` schedules (Windows)

Before any suite: dilc and the host dilc (`net-req/req-build-dilc.ps1`, incremental like the
script suites: a run with nothing changed leaves `dilc.exe` as it was), then every CMake suite
configured side by side (`cmake-suite.ps1 -ConfigureOnly`) and each shared build they name
built once, side by side (`cmake-suite.ps1 -Key`). Then the suites, the longest first by the
times the last run left in `build\dt-logs\times.json` (one with no time yet goes first). How many
at a time: one per 4 GB of RAM, or, when every suite has a time and every CMake suite its build
dir and nothing under `dil\` is newer than the last finished run (a run of suites built before), half the cores. `-Jobs` overrides it.
Shared builds run one per 8 GB of RAM, whatever `-Jobs` says. A suite or shared build still going after `-JobTimeout` seconds
(1800 by default, 0 for none) is stopped and counted as failed, so a hung compiler cannot keep the run from its totals.

### The script suites' shared build (Windows)

A script suite hands its `cl` line to `harness/dil-cl.ps1`'s `Invoke-DilCl` instead of a
`build.bat`. The runtime it lists (everything under `dil\`) compiles once per set of flags into
`build\dt-objs\<key>\` and is shared by every suite with those flags; the suite's own files
compile into its work dir. Both are compiled again only when the source or a repo header it
included is newer than the object, so a second run of an unchanged suite only runs it (a few
seconds instead of minutes). The controls' C++ is generated once per style into
`build\dt-objs\controls-*` (`Get-DilControls`), and vcvars64's environment is read once.
A compile or link counts as done only once the
harness has written its `<file>.ok` stamp (length and time) after cl said it succeeded, so what a
run killed half way left -- a truncated object newer than its source -- is built again rather
than linked (`harness/stamp-test.ps1`). Delete `build\dt-objs` to start over.

### Bundles

Suites that built the same runtime with the same flags are also linked into one exe and run in
one process; `dil-test.ps1` runs the bundle, not its suites (their lines there say which bundle
has them). Each suite keeps its own script, which builds it alone, for running by hand. A
bundle's `-TestArgs 'Suite/*'` runs one suite, `-shuffle` mixes them. A crash runs the tests
after it again (`Invoke-DilTestExe`). The Linux and macOS runs still run the suites one by one.

| Bundle | Suites in it |
| --- | --- |
| `regress/probes-material-bundle.ps1` | the material probes `regress/dtest-run.ps1` builds: zero-size, js-numbers, dilc-1028/1028b/1029/1101/1111, checkables-1111, ctl-1112, buttons-1115, common-1115, touch-1115, wheel-1115, mirror-1112, keynav-1111, pointer-1111, xform-drag-1111, flick-1111, text-mouse-1112, listnav-1111, pathview-1112, text-report-1111, path-1112, image-1112, framework-1102f, framework-1102g, fast-textures, box-shadow, render-probe, render-review, hairline, sdf-text, stencil-fill, app-font, kern-input, text-features, and an app's phone probes (`phone-test.ps1`) |
| `controls-core/api-matrix-test.ps1` | which of the members the controls share (the padding family, the font and icon groups, the states, `click()`...) each control takes, compiled with dilc alone and compared with `api-matrix.txt` (`-Update` rewrites it): a control that loses one fails, and one that gains one says so |
| `controls-core/controls-core-bundle.ps1` | basic, calendar, controls, delay-link, flow, keyboard, nav, overlay, signals, stack, text |
| `runtime-models-views/models-views-bundle.ps1` | blocks, chooser, created, models, pathview, placement, stage5, table, tree, views, and `runtime-platform`'s platform and paint-cache |
| `runtime-models-views/models-runtime-bundle.ps1` | the six `*-runtime-dtest.ps1`, and `net-req/scroll-runtime-dtest.ps1` |
| `runtime-platform/idle-notes-bundle.ps1` | idle, notes-sample |

Suites in one process see each other's process-wide state. A probe that sets the default
face or the app font puts it back when its suite ends (`regress/dtest_bundle.h`); a check of a
counter "since the process started" resets it first (`dil::reset_paint_cache_counters()`). A
bundle runs in its own work dir, so a file a suite writes where it runs lands there. A new suite
in a bundle needs its own DIL_TEST suite name; a `struct`, `enum` or component its `.dil` shares
a name with another screen's must be the same, or the linker keeps one layout for both without
a word (the bundle scripts refuse it: `Test-DilBundleNames`). Run the bundle with
`-TestArgs '-shuffle'` a few times to see that the order does not matter.

### The CMake suites' shared dil_support (Windows)

`harness/cmake-suite.ps1` configures every suite with `DIL_SHARED_SUPPORT_DIR=build\dt-support`.
`dil_support` (some 200 files) is then described by a recipe under `build\dt-support\<key>\`,
`<key>` a hash of its sources and of the flags it inherits from the suite, and built there once
by `dil/cmake/shared_support` (the first suite of a key builds it, the others wait and find it up to
date); each suite compiles an empty stub instead and links that library. A `dil_support` tied to
its build dir (Direct3D 11's shaders, IMAGE_HEIC) is built as before
(`dil/cmake/dil_shared_support.cmake`). Delete `build\dt-support` to start over. A suite's build
dir built by hand links the same library, so build it through `cmake-suite.ps1` (or rebuild the
key's `build\dt-support\<key>\build`) after changing `dil\`.

The shipped controls are shared the same way: a `ctl-<key>` dir holds their generated code
(`gen\`, which the suite includes) and `dil_controls.lib`, `<key>` a hash of the controls, dilc and
its arguments and the flags the suite's target compiles them with. The decision waits for the end
of the project's configure, when the targets' flags are final, and is all or none for a project:
its targets generate into one gen dir. A project keeps its own controls when any of its targets
shadows a control, uses `.req`/`.qry`/`.nav` files, or is compiled with something naming its build
dir (a define like `SHOT_OUT="${CMAKE_BINARY_DIR}/..."`).

`DIL_CCACHE=1` (with `ccache` on the PATH) makes `cmake-suite.ps1` compile through ccache too
(MSBuild runs a copy of it named `cl.exe`, one file a call). It is off by default because it does
not pay here: a clean run took 1,511 s with it against 1,272 s without, a warm one the same. What
the suites compiled alike was the generated controls, and no two suites' copies were the same file
(their `#line` directives name their build dir: 3.8% of the calls hit); with the controls shared
there is little left for it. The `#line` paths stay absolute, as compiler errors and debuggers
want them.

### Run by hand

These need something a fresh checkout or an unattended run doesn't have, so no runner calls them:

| Suite | Needs |
| --- | --- |
| `runtime-dyn/preview-layout-test.ps1`, `tooling-format-lint/editor-check.ps1` | the dashboard preview built (`.\tools\preview.ps1 -Project samples\dashboard -BuildOnly`) |
| `media-audio-codecs/audio-codecs.ps1` (its second opinion; the C++ part runs as `audio-codecs-test.ps1`) | Python `numpy` and `soundfile` |
| `media-audio/audio-test.ps1` without `-Offline` (the device tests make sound; `audio-offline-test.ps1` runs the rest) | a sound device |
| `media-image-formats/webp-test.ps1` (and its other `host-test.ps1` suites) | Python with Pillow (`host-test.ps1 -Python <python>` names one) |
| `runtime-crypto/crypto-vectors-android.ps1` | a phone |
| `dil/keepalive/test/keepalive-device-test.ps1` | a phone (it installs, then uninstalls, a small test app) |
| `controls-a11y/android-tree-device-test.ps1` | a phone (turns on Android's Accessibility Menu for a moment, then puts the settings back) |
| `controls-links/clip-win/clip_win_test.ps1` | the real clipboard (it replaces what it held) |
| `runtime-notify/cases.ps1`, `guide-fixes/compiler/cases.ps1` | nothing: compiler-case runners stay their own entry points like the other `cases.ps1` (`tools/linux/dilc_cases.py` runs `runtime-notify`'s on Linux) |

## Layout

| Folder | What it covers |
| --- | --- |
| `harness/` | the runners' helpers (`cmake-suite.ps1`, parallel runs, self-test) |
| `regress/` | regression suites kept from review passes: dated probe folders, `dtest-run.ps1`; `review2-test.ps1` (dil::doc against hostile markup, the glyph atlas, the decode pool; Windows only, in `dil-test.ps1`); `lsp-edge-test.ps1` (`dilc --lsp` on hostile input, `compiler-1018-p2\tool_lsp_edge.py` run from a copy under `build\`; in `dil-test.ps1`) |
| `runtime-png/` | PNG decoding |
| `runtime-anim/` | animations, first pass |
| `runtime-layout/` | positioning and layout |
| `runtime-input/` | input, focus, text input |
| `runtime-visuals/` | async loading, GIF, JPEG, paths, the draw list; `canvas-limits/` (CMake), Canvas image data sized past what can be held; `animated-tile/` (CMake), AnimatedImage fillMode tiles |
| `runtime-anim-states/` | animation elements, states, views |
| `runtime-models-views/` | models, views, tables, trees, path views |
| `runtime-platform/` | i18n, idle, paint cache, platform, dynamic colour's `theme_role` |
| `runtime-fast-frames/` | frame pacing |
| `controls-core/` | the controls, keyboard, overlays, navigation, icons |
| `controls-nav/` | navigation (`navtest`) |
| `controls-a11y/` | overlay accessibility, UIA probes |
| `controls-links/` | links, clipboard, drag and drop |
| `controls-pick/` | file and media pickers |
| `text-layout/` | app font, bidi, collation, hyphenation, kerning, locales, text, Windows' fallback faces (and their table generators) |
| `text-strings/` | strings, regex, Unicode normalization (and their generators) |
| `text-markdown/` | Markdown |
| `net-core/` | JSON, networking units, the WinHTTP backend, dil::work's download task |
| `net-req/` | `.req` requests, gesture and scroll runtime |
| `net-http/` | streamed JSON, cookies, cache, proxies, WebSocket, pinning |
| `qry-core/` | the `.qry` layer |
| `qry-legacy/` | legacy databases |
| `qry-entities/` | entities |
| `qry-docs/` | the examples in `docs/qry/` |
| `qry-sqlite-system/` | Android's system SQLite (3.22) |
| `media-audio/` | audio decoding and the Audio element |
| `media-image-formats/` | WebP, AVIF, HEIC, GIF streaming |
| `media-encode/` | encoders |
| `media-zip/` | ZIP writer |
| `lang-gfx/` | graphics language cases; `shader-values-dtest.ps1`: what a ShaderEffect computes, on OpenGL and on Direct3D 11 (Windows only, in `dil-test.ps1`; `regress/dtest-run.ps1 -D3D11` puts both backends in the program) |
| `lang-logic-types/` | logic, types and declarations cases |
| `apps-calculatortheme/` | a SwipeDelegate inside an open Drawer, found building the calculatortheme app |
| `apps-calculator/` | the calculator's expression engine and key machine |
| `build-manifest/` | the central `Manifest.json`: each platform's reader (run in CMake script mode) merges it under the platform manifest, the version from it, the build-all scripts' discovery (`tools/windows/dil-manifest.ps1`, `tools/linux/manifest_apps.py`) and the Android label |
| `dil-cli/` | the `dil` command-line tool: the apps `--create` writes (plain, `--add-db`, `--from-skeleton`) and four of them built for Windows, `--list`, `--set-dil-root` (in a registry key of its own), and `--install` / `--install-local` into a `DIL_HOME` of its own; `-Part quick` leaves the builds out |
| `dil-versions/` | installed DIL versions: `dil-install.cmake` from a throwaway repository's tag (refusals, the install, `-List`), `dil-use.cmake`'s choice (a version, `local`, `DIL_LOCAL`, errors), and an app built for Windows on the version, its `dil_support` built once and reused, switched to the working tree and back |
| `desktop-system/` | `dil::autostart`, `dil::volume`, `dil::sysstats`, `dil::nowplaying` against the machine it runs on; the nowplaying publisher over a stub backend |
| `runtime-dyn/` | `dil::dyn` data layouts, the preview's layout reload, the schema |
| `runtime-pacing/` | `dil::FramePacer` |
| `runtime-crypto/` | `dil::crypto` against RFC/NIST and generated vectors (`-android` runs it on a phone) |
| `runtime-date/` | `dil_date`'s zones, parsing, relative time, the reference's fixed formats and DST arithmetic against node's ICU (`oracle.js` makes `oracle.txt`) and the reference; zones read from `tzdata-mini` (Android's tzdata format, cut from a phone by `make-mini-tzdata.py`) and from the system's |
| `runtime-notify/` | notification and work compiler cases (`cases.ps1`); the Windows toast tap key (`tap-key-dtest.ps1`, Windows only) |
| `media-audio-codecs/` | Opus and MP3 encoders, Opus decoder, the converter (needs Python `soundfile` + `numpy`) |
| `debugger-lines/` | `--debug-lines`: the `.dilmap` golden and the `#line` coverage (`lines-test.ps1`) |
| `tooling-format-lint/` | `dilc --format` and `--lint` cases (`cases-test.ps1`), the layout editor (`editor-check.ps1`) |
| `controls-links/clip-win/` | the Windows clipboard on the real clipboard (replaces what it held: run by hand); `dib-test.ps1`, its DIB reader on DIBs made in memory (in `dil-test.ps1`) |
| `guide-accessibility/` | the accessibility guide's sample (`a11yguide-test.ps1`) |
| `guide-beginners/` | every example in `docs/beginners/` and `docs/CPP_FOR_DIL.md` compiled (`beginners-docs-test.ps1`, over `runtime-platform/doc-examples.ps1`) |
| `guide-creating-an-app/` | the delegate-tap probe from the app guide (CMake) |
| `guide-fixes/` | the 2026-10-19 guide fixes: runtime suites (CMake) and compiler cases (`compiler/cases.ps1`) |

+$root+` / `ROOT` lines did not change.$root` / `ROOT` lines did not change.
