<#
.SYNOPSIS
    One entry point for every dil/test suite in the repo.

.DESCRIPTION
    Finds every CMakeLists.txt that calls dil_add_test() (a plain Glob + grep,
    not a hand-kept list, so stage T6-T11 migrations need no edit here),
    configures and builds each as its own desktop project under
    build\dt-<name>, runs `ctest -L dil` in it, and folds in the handful of
    suites that build with a raw cl.exe of their own instead of CMake
    (dil/test/proof/harness-selftest.ps1 and the *-dtest.ps1 proofs from
    T2/T3/T4 -- $ScriptSuites below; add a line there as T6-T11 add more of
    this shape). One table at the end, one process exit code: the number of
    suites that failed.

    -Device additionally cross-builds each CMake suite's own dil_add_test()
    targets for arm64 and runs them on the phone through
    tests\dil-test-device.ps1 -- a plain executable's own suites only; a
    suite built through dil_android_test_apk() (JNI, grab()) is its own APK
    and is not driven from here (build.ps1 -Project ... -Install, by hand).
    Running against a real device is the user's own step, same as everywhere
    else in this project: this script is for someone to run, not something
    this session runs against your phone on its own.

.EXAMPLE
    .\tests\dil-test.ps1
    .\tests\dil-test.ps1 -Filter an app
    .\tests\dil-test.ps1 -Suites an app's suite -Test profileedit
    .\tests\dil-test.ps1 -Suites dil\test\selftest,dil\test\proof\t4
    .\tests\dil-test.ps1 -Device -Serial <serial>
    .\tests\dil-test.ps1 -Jobs 6 -Verbose

.NOTES
    Suites run side by side (-Jobs caps how many; by default one per 4 GB of RAM), each in a process of its
    own with its output in build\dt-logs\<suite>.log; the console gets one
    line per finished suite, the tail of the log for a failure, and the
    totals. -Verbose then runs each failed suite again, alone and in the
    foreground, with its whole output on the console: a suite that passes
    alone but failed beside the others is a clash between suites, not a bug
    in the code under test. Suites in $SerialSuites (fixed ports) never run at
    the same time as each other. Before any suite starts, dilc is built once
    (build\dil-framework, and req-build-dilc.ps1's host dilc when a selected
    suite uses it); CMake suites are configured with DIL_PREBUILT_DILC=ON so
    none rebuilds it under the others.


    DIL Test (final sweep) made this script the one place that
    runs everything dil/test knows about, desktop-side: every CMake
    dil_add_test() project plus all 53 raw-cl.exe *-dtest.ps1 scripts T2-T11
    added (see $ScriptSuites below). Three groups of older per-version
    scripts are deliberately NOT called from here, because they check
    something dil/test doesn't or because dil/test doesn't reach them yet:

    - Compiler-diagnostics runners, over .dil/.req fixtures, not an app or a
      dil::test::Screen: cases.ps1 (v2.3, v2.5, v4's stage1-cases.ps1, v5,
      v6, v7, v8, v9, v10, v11) and v14's req-error-test.ps1. DIL Test's
      own text calls these out by name as staying exactly as they are.
    - Doc and build tooling with nothing to port: doc-examples.ps1 and
      show-failing-examples.ps1 (v11), gen-controls.ps1 (v10, which every
      *-dtest.ps1 above already calls itself), build-dilc.ps1 (v9),
      req-build-dilc.ps1/req-app-build.ps1 (v14), memory-audit.ps1/
      sample-stacks.ps1 (v11), panel-click.ps1/panel-drive.ps1/
      bmp-to-png.ps1 (v13), pull-font.ps1/inspect-test.ps1/reload-test.ps1/
      msvc-syntax-check.ps1 (v3), pacing.ps1/startup-pacing.ps1 (v7).
    - Device-only scripts, which stay their own entry points the same way
      tests\dil-test-device.ps1 (this script's own -Device flag) does:
      device.ps1 (v7), device-stage3.ps1 (v11), install-as.ps1 (v13).
    - The seven -probe files T9 looked at and left manual (only two,
      flow-probe/stack-probe, gained a real *-dtest.ps1 above -- see
      DIL Test's notes): screen-test.ps1 (v10) is still how a person
      runs gallery-probe.cpp/split-probe.cpp/swipe-probe.cpp by hand,
      sample-test.ps1 -Probe (v11) still runs notes-probe.cpp, and
      controls-test.ps1 (v11) still runs rep-probe.cpp's timing, none of
      which fit a pass/fail suite.

    Every OTHER old per-version driver -- the *-test.ps1/all-suites.ps1/
    screen-test.ps1/runtime-test.ps1 scripts that used to be the only way to
    run a now-ported harness -- is superseded for day-to-day testing by the
    *-dtest.ps1 this script already runs, and is kept unmodified beside its
    port per the intermediary-artifacts policy: still buildable and
    comparable by hand, just no longer this script's job to re-run every
    time.
#>
[CmdletBinding()]
param(
    # A substring against each suite's directory: which suites run.
    [string] $Filter,

    # A ctest -R regex applied within each CMake suite: which of its tests run.
    # A suite in which it matches nothing is reported failed ("no tests ran").
    [string] $Test,

    # Restrict to these CMake-suite directories (relative to the repo root);
    # default is every dil_add_test()-using CMakeLists.txt found.
    [string[]] $Suites,

    [switch] $Device,
    [string] $Serial = $env:ANDROID_SERIAL,

    [switch] $Rebuild,

    # How many suites run at the same time. The default picks one per 4 GB of
    # RAM (at least 1, at most one per core): each suite's own build already
    # uses every core (cl /MP, msbuild /m), so memory is what runs out first.
    # 1 runs them one after another; 0 starts them all at once.
    [int] $Jobs = -1,

    # Seconds a suite or a shared build may take before it is stopped and
    # counted as failed, so one that hangs cannot keep the run from its totals.
    # 0 is no limit.
    [int] $JobTimeout = 1800,

    # 'windows' runs the Windows suites instead: the shipping
    # host and Direct3D 11 -- tools\windows\windows-suite.ps1; -Rebuild also builds
    # the apps first.
    [ValidateSet('desktop', 'windows')]
    [string] $Platform = 'desktop'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
# powershell -File hands a comma list over as one string.
$Suites = @($Suites | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

if ($Platform -eq 'windows') {
    & (Join-Path $root 'tools\windows\windows-suite.ps1') -Build:$Rebuild
    exit $LASTEXITCODE
}

# Suites that build with their own raw cl.exe, not through
# dil_add_test()'s CMake path -- see each script's own header for why. Add a
# line here when a future stage ports one more of these; dropping one that a
# later stage folds into a CMake project is just deleting its line.
#
# T11 (final sweep) folded in every *-dtest.ps1 stage T6-T10 (and T11 itself)
# added beside this original five -- one line per script, found with
# `Get-ChildItem -Recurse -Filter *-dtest.ps1`, every one of which already
# accepts -Quiet the way this loop calls it.
$ScriptSuites = @(
    'dil\test\proof\harness-selftest.ps1',
    # The shared build's completion stamps: what a killed run left is built again.
    'tests\harness\stamp-test.ps1',

    # T2/T3 proofs.
    'tests\runtime-platform\backchain-dtest.ps1',
    # tests\runtime-models-views\chooser-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\pathview-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    'tests\net-req\req-element-dtest.ps1',

    # T6: v2.3-v6.
    'tests\runtime-png\png-dtest.ps1',
    'tests\runtime-anim\anim-dtest.ps1',
    'tests\runtime-layout\layout-dtest.ps1',
    'tests\runtime-input\input-dtest.ps1',
    'tests\runtime-input\text-dtest.ps1',
    'tests\runtime-input\win32-chars-dtest.ps1',

    # T7: v7-v8.
    'tests\runtime-visuals\async-dtest.ps1',
    'tests\runtime-visuals\gif-dtest.ps1',
    'tests\runtime-visuals\jpeg-dtest.ps1',
    'tests\runtime-visuals\path-dtest.ps1',
    # Paths' fills against path_fill_contains(): crossing contours split, the ear
    # clipper; 2026-11-08: a straight run of points (a side cut many times) stalled
    # the clipping, and the fan it fell back to painted twice.
    'tests\lang-gfx\g1-path-test.ps1',
    # What a ShaderEffect computes on OpenGL and on Direct3D 11 (2026-11-12e): a do-while
    # left in its first pass and integer constants that wrap, both wrong through fxc.
    'tests\lang-gfx\shader-values-dtest.ps1',
    'tests\runtime-visuals\drawlist-dtest.ps1',
    # tests\runtime-visuals\render-probe-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-visuals\box-shadow-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-visuals\sdf-text-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-visuals\stencil-fill-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-visuals\render-review-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-visuals\hairline-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe

    'tests\runtime-visuals\under-color-dtest.ps1',
    'tests\runtime-anim-states\anim-elements-dtest.ps1',
    'tests\runtime-anim-states\layout-anim-dtest.ps1',
    'tests\runtime-anim-states\states-dtest.ps1',
    'tests\runtime-anim-states\view-dtest.ps1',

    # T8: v9 (models and views).
    # tests\runtime-models-views\blocks-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\created-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\models-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\views-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\placement-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\stage5-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\table-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\tree-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-models-views\pathview-runtime-dtest.ps1 -- in tests\runtime-models-views\models-runtime-bundle.ps1's one exe
    # tests\runtime-models-views\queue-runtime-dtest.ps1 -- in tests\runtime-models-views\models-runtime-bundle.ps1's one exe
    # tests\runtime-models-views\sortfilter-runtime-dtest.ps1 -- in tests\runtime-models-views\models-runtime-bundle.ps1's one exe
    # tests\runtime-models-views\table-runtime-dtest.ps1 -- in tests\runtime-models-views\models-runtime-bundle.ps1's one exe
    # tests\runtime-models-views\tree-runtime-dtest.ps1 -- in tests\runtime-models-views\models-runtime-bundle.ps1's one exe
    # tests\runtime-models-views\view-runtime-dtest.ps1 -- in tests\runtime-models-views\models-runtime-bundle.ps1's one exe
    # 2026-10-30: the T8 suites marked '-- in ...' above (and net-req's scroll-runtime,
    # which built the same runtime), linked into one exe for the seven screens and one
    # for the seven plain C++ suites, each run in one process.
    'tests\runtime-models-views\models-views-bundle.ps1',
    'tests\runtime-models-views\models-runtime-bundle.ps1',

    # T9: v10-v11 (controls, i18n, platform).
    # tests\controls-core\basic-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    # tests\controls-core\calendar-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    # tests\controls-core\delay-link-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    # tests\controls-core\controls-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    'tests\controls-core\icon-dtest.ps1',
    # 2026-10-30: the eleven controls-core suites marked '-- in ...controls-core-bundle.ps1'
    # here and under T11, which built the same runtime with the same flags around one
    # screen each, linked into one exe and run in one process.
    'tests\controls-core\controls-core-bundle.ps1',
    # tests\controls-core\keyboard-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    # tests\controls-core\nav-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    # tests\controls-core\overlay-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    # tests\controls-core\signals-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    # tests\controls-core\text-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    'tests\runtime-platform\i18n-catalog-dtest.ps1',
    'tests\runtime-platform\i18n-unit-dtest.ps1',
    # tests\runtime-platform\idle-dtest.ps1 -- in tests\runtime-platform\idle-notes-bundle.ps1's one exe
    # tests\runtime-platform\notes-sample-dtest.ps1 -- in tests\runtime-platform\idle-notes-bundle.ps1's one exe
    # tests\runtime-platform\paint-cache-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # tests\runtime-platform\platform-dtest.ps1 -- in tests\runtime-models-views\models-views-bundle.ps1's one exe
    # 2026-10-30: idle and notes-sample, which built the same runtime with the
    # material controls and no test hooks, linked into one exe; platform and
    # paint-cache, with stage5 and table above, joined models-views-bundle.ps1.
    'tests\runtime-platform\idle-notes-bundle.ps1',

    # T10: v13-v14 (net, json, req).
    'tests\net-core\json-unit-dtest.ps1',
    'tests\net-core\net-unit-dtest.ps1',
    'tests\net-core\download-task-dtest.ps1',
    # a Windows toast's tap URI carries the install's key (review 2026-11-04h)
    'tests\runtime-notify\tap-key-dtest.ps1',
    'tests\net-core\net-win32-dtest.ps1',
    'tests\net-req\req-live-dtest.ps1',
    'tests\net-req\req-unit-dtest.ps1',
    # tests\net-req\scroll-runtime-dtest.ps1 -- in tests\runtime-models-views\models-runtime-bundle.ps1's one exe
    'tests\net-req\gesture-probe-dtest.ps1',

    # T11: the two of v10's seven manual probes that turned out to have a
    # real yes/no verdict once looked at again (flow-probe.cpp / stack-
    # probe.cpp's own printed lines) -- see DIL Test's notes for why
    # the other five (gallery, split, swipe, notes, rep) stay manual.
    # tests\controls-core\flow-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe
    # tests\controls-core\stack-dtest.ps1 -- in tests\controls-core\controls-core-bundle.ps1's one exe

    # The .qry layer, written as a dil::test program from the start.
    'tests\qry-core\qry-unit-dtest.ps1',

    # Rows into entities, mapping, the statement cache.
    'tests\qry-core\qry-map-dtest.ps1',

    # Statements dilc writes (select, insert, upsert, update, delete).
    'tests\qry-core\qry-gen-dtest.ps1',

    # Per-thread connections, the database worker, `into model`.
    'tests\qry-core\qry-async-dtest.ps1',

    # The `Query` element in a .dil (run, cancel, result.*, a
    # model's rows, the app's own connection), what dilc refuses of one, the
    # connection an app hands over (G2), and the .qry errors. None of the four
    # was listed here, and the element's suite had stopped compiling on
    # 2026-10-28 (an id named as a property) with nobody told (2026-11-14c).
    'tests\qry-core\qry-element-dtest.ps1',
    'tests\qry-core\qry-element-error-test.ps1',
    'tests\qry-core\qry-g2-dtest.ps1',
    'tests\qry-core\qry-error-test.ps1',

    # The .qry suites again on SQLite 3.22 (an `SQLITE system`
    # app's engine and preview), and lists past its 999 marks.
    'tests\qry-sqlite-system\qry-322-dtest.ps1',
    # dil::sql's own promises on the bundled engine and on 3.22 (the phone runs the
    # same suite over Android's SQLite: devtest-run.ps1). 2026-11-02i: exec()
    # keeps a trigger whole past a CASE's END, and a table named `trigger`.
    'tests\qry-sqlite-system\sqlsys-conformance-dtest.ps1',

    # Suites that sat under tools\ until the 2026-10-22 sweep moved them here.
    # Run by hand, because they need what a fresh checkout lacks (tests\README.md):
    # runtime-dyn\preview-layout-test.ps1 and tooling-format-lint\editor-check.ps1 (the
    # dashboard preview, built), media-audio-codecs\audio-codecs.ps1 (Python numpy + soundfile).
    'tests\apps-calculator\engine-test.ps1',
    # The apps' own suites live with the apps, outside this repository
    'tests\debugger-lines\lines-test.ps1',
    'tests\guide-accessibility\a11yguide-test.ps1',
    # The beginners' guides and C++ for DIL: every example compiled (dilc, and
    # the NDK's clang for the C++), through doc-examples.ps1.
    'tests\guide-beginners\beginners-docs-test.ps1',
    'tests\runtime-crypto\crypto-vectors.ps1',
    # dil_date's zones (TZif and Windows' ICU against node), parsing, relative
    # time in ten languages, the ISO/RFC formats, DST arithmetic.
    'tests\runtime-date\date-modern-test.ps1',
    'tests\runtime-dyn\dyn-test.ps1',
    'tests\runtime-pacing\pacer-test.ps1',
    # A root built only through Component& (registry, dil::rooted()): build() is not virtual.
    'tests\runtime-platform\rooted-build-dtest.ps1',
    'tests\tooling-format-lint\cases-test.ps1',
    # dilc --lsp on hostile input: malformed JSON, positions past the text and
    # past int, unterminated constructs (regress\compiler-1018-p2's probe).
    'tests\regress\lsp-edge-test.ps1',

    # An app-owned counter, `ensure column`, a Baseline, on
    # files of every age.
    'tests\qry-legacy\legacy-dtest.ps1',

    # Streamed JSON, cookie jars and the public suffix list, the
    # HTTP cache, proxy authentication (DIL's own and WinHTTP's), WebSocket
    # (DIL's framing and WinHTTP's), the WebSocket element, and the proof that
    # a wrong pin sends nothing. The ones with a server start it themselves
    # (Python, on 127.0.0.1).
    'tests\net-http\json-stream-test.ps1',
    'tests\net-http\cookies-test.ps1',
    'tests\net-http\cache-test.ps1',
    'tests\net-http\proxy-test.ps1',
    'tests\net-http\winhttp-proxy-test.ps1',
    'tests\net-http\ws-test.ps1',
    'tests\net-http\ws-element-test.ps1',
    'tests\net-http\pin-leak-test.ps1',

    # The 2026-10-23 algorithms review: the rich-text parser's attributes and
    # Markdown, dilc --subset-font (FONTS ... GLYPHS), and a TCP socket's writes
    # taken a piece at a time (Windows only: it stands in for ws2_32's send()).
    'tests\text-markdown\md-test.ps1',
    'tests\text-layout\font-subset-dtest.ps1',
    'tests\net-core\tcp-send-test.ps1',
    # dil::net::tcp::Server, queued(), peer(), on_drained (an app's server).
    'tests\net-core\tcp-server-test.ps1',
    # dil::autostart, dil::volume, dil::sysstats, dil::nowplaying against this machine.
    'tests\desktop-system\desktop-system-test.ps1',
    # dil::color::theme_role's kept schemes (Themes read in turn).
    'tests\runtime-platform\theme-role-test.ps1',
    # 2026-11-10: the apps' central Manifest.json under each platform's own (a key
    # there wins), the version from it, the build-all scripts' discovery; the
    # readers run in CMake's script mode, nothing built.
    'tests\build-manifest\manifest-test.ps1',
    # 2026-11-15: no dynamic_cast/typeid in what apps build with /GR- (the suites
    # build with RTTI on, so one passed them all and crashed an app at start).
    'tests\runtime-platform\no-rtti-test.ps1',
    # 2026-11-10: installed DIL versions -- dil-install.cmake from a throwaway
    # repository's tag, dil-use.cmake's choice, and an app built for Windows on
    # the version (dil_support built once into it), switched to the working tree
    # and back. A few minutes; its own DIL_HOME under build\versions-test.
    'tests\dil-versions\versions-test.ps1',
    # The dil command-line tool: the apps it starts (three built), its two ways to
    # install a version (from the working tree, from a stand-in for GitHub).
    'tests\dil-cli\cli-test.ps1',

    # The second 2026-10-23 algorithms review: the HEIF container parser on
    # files written to make it hold or work too much (no Python needed).
    'tests\media-image-formats\heif-limits-test.ps1',

    # 2026-10-24: pair kerning (dil_font.cpp, Open Sans's kern table under its
    # empty GPOS): every walk along a line kerns alike, and TextInput/TextEdit's
    # caret and wrapping agree with what is drawn.
    'tests\text-layout\kern-dtest.ps1',
    # tests\text-layout\kern-input-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\text-layout\text-features-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # Second 2026-10-24 algorithms review: shaped, a face with Extension GPOS
    # pairs and a kern table (Arial) is kerned once, not from both.
    'tests\text-layout\kern-shaping-dtest.ps1',
    # The CLDR locale tables, numbers and dates; 2026-11-01: date pattern
    # letters as writes them (z, yyy, '' inside quotes).
    'tests\text-layout\locale-dtest.ps1',
    # UAX #14, every rule, against Unicode's LineBreakTest.txt (2026-11-05f:
    # DIL had "the simple part" in the complex path and blanks in the plain one).
    'tests\text-layout\linebreak-dtest.ps1',
    # Following the system's language (dil::i18n, dil::dyntr); 2026-11-03e: a
    # Translator's languageChanged handler may destroy another one.
    'tests\text-layout\i18n-system-dtest.ps1',
    # Windows' last-resort CJK faces: 2026-11-07, the enclosed and compatibility letters,
    # Bopomofo and the radicals had none.
    'tests\text-layout\win32-fallback-dtest.ps1',
    # NFC/NFD against NormalizationTest.txt, language case mappings; 2026-11-02b:
    # UTF-8 that cannot be (overlong, surrogate, past U+10FFFF) is U+FFFD.
    'tests\text-strings\normalize-dtest.ps1',
    # Regular expressions, compiled by dilc and interpreted, against node's
    # answers for regex_corpus.jsonl (needs node on PATH). 2026-11-02h: a
    # repeated group's captures reset each pass; a lookaround's are taken back.
    'tests\text-strings\regex-test.ps1',
    # The string builtins and dil::uni against Unicode's case and grapheme
    # tables; 2026-11-05: padStart/padEnd as bounded as repeat(), a fill of
    # no characters pads nothing (it had stopped linking: toFixed needs dil.cpp).
    'tests\text-strings\strings-test.ps1',
    # The accessibility tree over what dil::overlay draws (menus, popups,
    # dialogs); 2026-11-02h: nodes that only moved are pushed again.
    'tests\controls-a11y\overlay-a11y-test.ps1',
    # dil::audio offline (decoders, resampler, mixer, Player, Clip); 2026-11-01b:
    # a muted voice plays on, six channels stay put, a crafted Ogg is refused.
    'tests\media-audio\audio-offline-test.ps1',
    # The Opus/MP3 encoders and the Opus decoder (C++ part; the Python second
    # opinion stays by hand). 2026-11-01b: Opus decodes as it is read, and seeks.
    'tests\media-audio-codecs\audio-codecs-test.ps1',

    # 2026-10-24: a later font::set_app_font() (an app's font size setting)
    # lays a plain Text and what holds it out again, not only its glyphs.
    # tests\text-layout\app-font-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe

    # Fast frames (2026-10-20): drawn as a full frame would, refused where they
    # cannot be. 2026-10-24: a Timer and an animation's delay keep time through
    # them (an app's ToolTip delay took seconds while its spinner turned).
    'tests\runtime-fast-frames\fast-dtest.ps1',
    # 2026-10-28 rendering review: a popup's frame that rewrites a texture the
    # kept list samples makes the next fast frame refuse; a new glyph leaves
    # the atlas page's version alone (with a GL context, through dtest-run).
    # tests\runtime-fast-frames\fast-textures-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe

    # 2026-10-24 DIL review: toFixed() takes a tie up, a real as text is
    # spelled as JavaScript spells it, Dil.tint() composes the alpha, and
    # parseInt/parseFloat read the number a string starts with.
    # tests\lang-logic-types\js-numbers-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # dilc review 2026-10-28: what it fixed, run, and its compile-time cases.
    # tests\lang-logic-types\dilc-1028-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    'tests\lang-logic-types\dilc-1028-cases-test.ps1',
    # ...and its second pass: operands left to right, NaN false, `a || b` over
    # two values, escapes in holes, Number()/toFixed()/Math.max as JavaScript
    # has them; and --png-to-icns given a picture that is not square.
    # tests\lang-logic-types\dilc-1028b-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    'tests\media-encode\icns-square-test.ps1',
    # dilc review 2026-10-29: arguments naming stored state are copies for a
    # callee that writes, int sums and indexes keep left to right, a for's step
    # on continue, on<Prop>Changed for a write into part of a property, an
    # enum local's default (its compile-time cases are in dilc-1028-cases).
    # tests\lang-logic-types\dilc-1029-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # dilc review 2026-11-01: a derived handler's parameters merged in one pass,
    # \u{...} in a template literal, Clipboard.* through dil::globals_epoch()
    # to a computed global and a hidden page, if chains picked once (its
    # compile-time case, a non-UTF-8 import, is in dilc-1028-cases; the .po
    # check in i18n-catalog-dtest)...
    # tests\lang-logic-types\dilc-1101-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # dilc review 2026-11-11: a property reading the size of a Column of `for`
    # rows, what reads that property after a block made copies, removeAt's
    # index taken before the walk down.
    # tests\lang-logic-types\dilc-1111-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
# tests\controls-core\checkables-1111-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\ctl-1112-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\buttons-1115-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\common-1115-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\touch-1115-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\wheel-1115-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1123b-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1123c-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1123d-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1123e-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1123f-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1124-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1124b-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1124c-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1124d-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\controls-core\review-1125-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # Cascading submenus (the Menu.cascade, 2026-11-28).
    'tests\controls-core\menu-cascade-dtest.ps1',
    # Which of the shared members (padding, font, icon, the states, click()...)
    # each control takes, against the table kept beside it: dilc only.
    'tests\controls-core\api-matrix-test.ps1',
    # tests\controls-core\mirror-1112-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-models-views\pathview-1112-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # Keys, KeyNavigation and Keys.forwardTo against the reference Quick, 2026-11-11.
    # tests\runtime-input\keynav-1111-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-input\pointer-1111-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-input\flick-1111-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-input\text-mouse-1112-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-input\cursor-1229-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-visuals\path-1112-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\runtime-visuals\image-1112-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and a screen reader starting reaches the names below a holder at rest
    # (built with --accessibility, so on its own).
    'tests\lang-logic-types\dilc-1101-names-dtest.ps1',
    # ...and Row, Column, Grid and Flow leave out a child with no width or no
    # height, as the positioners do.
    # tests\runtime-layout\zero-size-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and a binding reading what a component instance measures to hears it
    # change after its first measure (2026-11-01).
    # tests\runtime-layout\instance-measure-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and a mirrored Column leaves its unanchored children at their own x, as
    # the does (2026-11-05f).
    # tests\runtime-layout\column-mirror-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and a Dial turns from startAngle to endAngle, pointed as the is (2026-11-05f).
    # tests\controls-pick\dial-angles-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and ColorPicker / ColorPickerPalette pick, wrap and take keys (2026-11-18).
    # tests\controls-pick\color-picker-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and Layout.*StretchFactor shares room as the layouts do (2026-11-05f).
    # tests\runtime-layout\stretch-factor-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and a NaN, an infinity or INT_MAX written for a frame leaves the screen right afterwards (2026-11-14).
    # tests\runtime-layout\not-a-number-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and what was sized in pixels follows a change of the display's scale (2026-11-14).
    # tests\runtime-layout\scale-change-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and a StackLayout's page shown for the first time is laid out at once (2026-11-14d).
    # tests\runtime-layout\stack-page-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and a TopToBottom Flow is as wide as its columns (2026-11-21d).
    # tests\runtime-layout\flow-columns-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and a ListView or GridView laid out right to left places as the reference's (2026-11-05f).
    # tests\runtime-models-views\list-rtl-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and Dil.locale(name) and toLocaleString(locale, format, precision) compile (2026-11-05f).
    # tests\lang-logic-types\locale-names-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and string and list methods answer as JavaScript's (2026-11-05f).
    # tests\lang-logic-types\js-strings-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # ...and arithmetic and Math.* answer as JavaScript's (2026-11-05f).
    # tests\lang-logic-types\js-math-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # The core runtime review of 2026-11-02f: re-entrant creates, MouseArea
    # drags, dangling drags, reparent loops, hidden anchors and handlers,
    # negative z, centring, Timer.
    # tests\regress\framework-1102f\framework-1102f-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # The review of 2026-11-02g: focus settle, TextField focus through its
    # editor, polled bindings' first frame, currentIndexCleared, long press,
    # TableView's current row, TreeChildren's root.
    # tests\regress\framework-1102g\framework-1102g-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # The whole-DIL review of 2026-11-04: GridLayout's placement,
    # string literals' escapes as JavaScript's.
    # tests\regress\framework-1104\framework-1104-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # The whole-DIL review of 2026-11-06: a created instance moved to another
    # owner wakes that one, a right-to-left ScrollBar's handle, an ImageData
    # grown by its script.
    # tests\regress\framework-1106\framework-1106-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # tests\regress\framework-1110\framework-1110-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # The review of 2026-11-15: controls driven by a mouse, a finger, at any
    # scale and clock; popups over each other; a state's way back to a height.
    # tests\regress\framework-1115\framework-1115-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # The second review of that day: a host that sleeps until asked for a
    # frame shows what one drawing every frame shows.
    # tests\regress\framework-1115b\framework-1115b-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # 2026-11-16: a window is the same whatever goes on in another window.
    # tests\regress\framework-1116\framework-1116-dtest.ps1 -- in tests\regress\probes-material-bundle.ps1's one exe
    # The converter's compat headers at run time (2026-11-04): Variant's
    # double-to-integer rounding, arg()'s field widths, SqlQuery's bind / exec
    # rounds. Windows only (cl).
    'dil\convert\compat-tests\compat-variant-test.ps1',
    # dil::doc against hostile markup -- deep selectors, unclosed tags, tables
    # nested past the cap, and (2026-11-02) colspans that wrapped the grid's
    # size and lengths past the reference's fixed-point range that paginated for minutes -- with
    # the glyph atlas, the decode pool and plural_index(INT_MIN). Windows-only
    # (cl, no dil/test), so not in dil-test.sh.
    'tests\regress\review2-test.ps1',
    # The Windows clipboard's DIB reader on DIBs made in memory (colour tables,
    # BITFIELDS masks, lying headers; 2026-11-02) -- not the clipboard itself,
    # which clip_win_test.ps1 checks by hand. Windows only.
    'tests\controls-links\clip-win\dib-test.ps1',
    # Links, shares, the clipboard over fake hooks, and drags and drops.
    'tests\controls-links\links-test.ps1',

    # 2026-10-30: the dil::test probes tests\regress\dtest-run.ps1 builds, the ones marked
    # '-- in ...probes-*-bundle.ps1' above, linked into one exe per style and run in one
    # process: one link and one GL context instead of twenty. Each keeps its own script
    # (still the way to build and run one by hand); a probe that changes the process's
    # fonts puts them back (tests\regress\dtest_bundle.h), and a crash runs the tests
    # after it again (tests\harness\dil-cl.ps1's Invoke-DilTestExe).
    'tests\regress\probes-material-bundle.ps1'
)

# Script suites that must not run at the same time as each other: they start
# local servers on fixed ports (proxy-test, winhttp-proxy-test and ws-test all
# use 18180-18185; ws-test and ws-element-test both use 18190). They still run
# beside every other suite, just one of these at a time. Add a suite here when
# it binds a fixed port or writes a fixed path outside its own build folder.
$SerialSuites = @(
    'tests\net-http\proxy-test.ps1',
    'tests\net-http\winhttp-proxy-test.ps1',
    'tests\net-http\ws-test.ps1',
    'tests\net-http\ws-element-test.ps1'
)

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmakeBin = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
$cmake    = Join-Path $cmakeBin 'cmake.exe'
$ctest    = Join-Path $cmakeBin 'ctest.exe'
if (-not (Test-Path $cmake)) { throw "no cmake at $cmake" }

# ---------------------------------------------------------------------------
# Discover every dil_add_test() CMake project.
# ---------------------------------------------------------------------------
function Test-CallsDilAddTest([string] $path) {
    # A comment mentioning dil_add_test( (dil/CMakeLists.txt's own doc comment
    # does) must not count as a project that has one; only a line whose first
    # non-blank character isn't '#' can.
    foreach ($line in Get-Content $path) {
        if ($line.TrimStart() -match '^[^#]*\bdil_add_test\s*\(') { return $true }
    }
    return $false
}

$cmakeSuiteDirs = Get-ChildItem -Path $root -Recurse -Filter 'CMakeLists.txt' -File |
    Where-Object { $_.FullName -notmatch '\\build\\' } |
    # A guide's step snapshots (tools\docs-guides\<guide>\stepN) are frozen
    # copies of its sample, paths and all; the sample's own suite is the one run.
    Where-Object { $_.FullName -notmatch '\\docs-guides\\[^\\]+\\step\d+\\' } |
    Where-Object { Test-CallsDilAddTest $_.FullName } |
    ForEach-Object { $_.DirectoryName }

if ($Suites) {
    $want = $Suites | ForEach-Object { (Resolve-Path -LiteralPath $_).Path }
    $cmakeSuiteDirs = $cmakeSuiteDirs | Where-Object { $want -contains $_ }
} elseif ($Filter) {
    $cmakeSuiteDirs = $cmakeSuiteDirs | Where-Object { $_ -match [regex]::Escape($Filter) }
}

# -Verbose is the common parameter [CmdletBinding()] gives this script: here it
# means "run the failed suites again, in the foreground", not Write-Verbose
# chatter from the cmdlets below.
$verboseRun = [bool]$PSBoundParameters['Verbose']
$VerbosePreference = 'SilentlyContinue'

# The PowerShell running this script (powershell.exe or pwsh), for the suites' own processes.
$psExe = (Get-Process -Id $PID).Path
$logs  = Join-Path $root 'build\dt-logs'
New-Item -ItemType Directory -Force -Path $logs | Out-Null

$rows = New-Object System.Collections.Generic.List[object]
function Add-Row([string] $suite, [string] $result, [int] $passed, [int] $failed, [double] $seconds = 0, [string] $log = '') {
    $row = [pscustomobject]@{ Suite = $suite; Result = $result; Passed = $passed; Failed = $failed
        Seconds = [Math]::Round($seconds, 1); Rerun = ''; Log = $log }
    $rows.Add($row)
    return $row
}

# ---------------------------------------------------------------------------
# What to run: one job per suite, each a PowerShell of its own.
# ---------------------------------------------------------------------------
# A script suite runs in a PowerShell of its own, as it does when run by hand.
# In this process its output would be captured, and Windows PowerShell then
# turns any stderr line of a tool it runs (dilc's warnings, its icon count) into
# an error that the suite's own 'Stop' throws on. A CMake suite runs through
# tests\harness\cmake-suite.ps1 the same way.
$jobList = New-Object System.Collections.Generic.List[object]
$needHostDilc = $false

foreach ($dir in $cmakeSuiteDirs) {
    $rel  = $dir.Substring($root.Length + 1)
    $key  = ($rel -replace '[\\/]', '-')

    # Suites for another platform's backends say so on their first line --
    # `# dil-test: linux-only` (D-Bus, BlueZ, Vulkan on the sysroot; tests/dil-test.sh
    # runs them) or `macos-only` (Cocoa, CoreBluetooth; they need a Mac to build).
    $only = (Get-Content (Join-Path $dir 'CMakeLists.txt') -TotalCount 1) -match '^#\s*dil-test:\s*(\w+)-only'
    if ($only -and $Matches[1] -ne 'windows') {
        Add-Row $rel "skipped ($($Matches[1])-only)" 0 0 | Out-Null
        continue
    }

    $argv = @((Join-Path $PSScriptRoot 'harness\cmake-suite.ps1'), '-Dir', $dir, '-Work', (Join-Path $root "build\dt-$key"))
    if ($Test) { $argv += @('-Test', $Test) }
    $jobList.Add([pscustomobject]@{ Suite = $rel; Kind = 'cmake'; Dir = $dir; Lane = ''
        Log = (Join-Path $logs "$key.log"); Argv = ($argv + @(if ($Rebuild) { '-Rebuild' })); RerunArgv = $argv })
}

foreach ($rel in $ScriptSuites) {
    if ($Filter -and $rel -notmatch [regex]::Escape($Filter)) { continue }
    if ($Suites -and -not ($Suites | Where-Object { $rel -match [regex]::Escape($_) })) { continue }
    $path = Join-Path $root $rel
    if (-not (Test-Path $path)) {
        Add-Row $rel 'missing script' 0 1 | Out-Null
        continue
    }
    $argv = @($path)
    # The host dilc (build\dilc-host) is built once below, not by each suite at the same time.
    if ((Get-Content -Raw $path) -match '\[switch\]\s*\$NoBuildDilc') { $argv += '-NoBuildDilc'; $needHostDilc = $true }
    $jobList.Add([pscustomobject]@{ Suite = $rel; Kind = 'script'; Dir = ''
        Lane = $(if ($SerialSuites -contains $rel) { 'serial' } else { '' })
        Log = (Join-Path $logs (($rel -replace '[\\/]', '-') -replace '\.ps1$', '.log'))
        Argv = ($argv + '-Quiet'); RerunArgv = $argv })
}

# ---------------------------------------------------------------------------
# dilc, once, before any suite starts (see DIL_PREBUILT_DILC in dil/CMakeLists.txt).
# ---------------------------------------------------------------------------
# dil/CMakeLists.txt on its own is a project that builds nothing but dilc, at the
# build\dilc every app and suite shares; the script suites use it as it is.
if ($jobList.Count) {
    $prepLog = Join-Path $logs 'prep-dilc.log'
    Write-Host "building dilc (log: $prepLog)"
    $fwWork = Join-Path $root 'build\dil-framework'
    $ErrorActionPreference = 'Continue'
    $prep = @(& $cmake -S (Join-Path $root 'dil') -B $fwWork 2>&1)
    $ok = $LASTEXITCODE -eq 0
    if ($ok) {
        $prep += @(& $cmake --build $fwWork --config Release --parallel 2>&1)
        $ok = $LASTEXITCODE -eq 0
    }
    if ($ok -and $needHostDilc) {
        $prep += @(& $psExe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $root 'tests\net-req\req-build-dilc.ps1') -Quiet 2>&1)
        $ok = $LASTEXITCODE -eq 0
    }
    $ErrorActionPreference = 'Stop'
    $prep | ForEach-Object { "$_" } | Set-Content -Path $prepLog -Encoding UTF8
    if (-not $ok) {
        Write-Host 'dilc did not build; no suite was run. The end of the log:' -ForegroundColor Red
        $prep | Select-Object -Last 25 | ForEach-Object { Write-Host "    $_" }
        exit 1
    }
}

# ---------------------------------------------------------------------------
# Running them.
# ---------------------------------------------------------------------------
function Format-Arg([string] $s) {
    if ($s -match '[\s"&|<>^()%!]') { return '"' + ($s -replace '"', '\"') + '"' }
    return $s
}

function Start-Suite($job) {
    # cmd does the redirection, so the log is stdout and stderr in the order written.
    $inner = (Format-Arg $psExe) + ' -NoProfile -ExecutionPolicy Bypass -File ' +
             (($job.Argv | ForEach-Object { Format-Arg $_ }) -join ' ')
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName        = $env:ComSpec
    $psi.Arguments       = '/d /s /c "' + $inner + ' > ' + (Format-Arg $job.Log) + ' 2>&1"'
    $psi.UseShellExecute = $false
    $psi.CreateNoWindow  = $true
    $job | Add-Member -Force NoteProperty Process ([System.Diagnostics.Process]::Start($psi))
    $job | Add-Member -Force NoteProperty Watch ([System.Diagnostics.Stopwatch]::StartNew())
    $job | Add-Member -Force NoteProperty Reaped $false
    $job | Add-Member -Force NoteProperty TimedOut $false
}

# What a suite's output says: its result and its pass/fail counts.
function Read-Result($job, [object[]] $lines, [int] $code) {
    if ($job.Kind -eq 'cmake') {
        $m = $lines | Select-String '^dil-test-result: (.*);(\d+);(\d+)\s*$' | Select-Object -Last 1
        if ($m) { return @($m.Matches[0].Groups[1].Value, [int]$m.Matches[0].Groups[2].Value, [int]$m.Matches[0].Groups[3].Value) }
        return @("failed (exit $code)", 0, 1)
    }
    $t = $lines | Select-String 'Totals: (\d+) passed, (\d+) failed' | Select-Object -Last 1
    if ($t) { return @('ran', [int]$t.Matches[0].Groups[1].Value, [int]$t.Matches[0].Groups[2].Value) }
    if ($code -eq 0) { return @('ran (exit 0)', 0, 0) }
    return @("failed (exit $code)", 0, $(if ($code -gt 0) { $code } else { 1 }))
}

function Write-SuiteLine($row) {
    if ($row.Failed -gt 0)             { $tag = 'FAIL'; $color = 'Red' }
    elseif ($row.Result -like 'skip*') { $tag = 'SKIP'; $color = 'DarkGray' }
    else                               { $tag = 'pass'; $color = 'Green' }
    $what = if ($row.Result -ne 'ran') { $row.Result } elseif ($row.Failed) { "$($row.Failed) failed, $($row.Passed) passed" } else { "$($row.Passed) passed" }
    Write-Host ('{0} {1,7:N1}s  {2}  ({3})' -f $tag, $row.Seconds, $row.Suite, $what) -ForegroundColor $color
}

# What each suite took last time (build\dt-logs\times.json, written at the end):
# the order to start them in, and whether this looks like a run of suites
# already built.
$timesFile = Join-Path $logs 'times.json'
$prevTimes = @{}
if (Test-Path $timesFile) {
    try {
        (Get-Content -Raw $timesFile | ConvertFrom-Json).PSObject.Properties | ForEach-Object { $prevTimes[$_.Name] = [double]$_.Value }
    } catch { $prevTimes = @{} }
}

# How many at a time. Building, memory runs out first -- each suite's build uses
# every core already (cl /MP, msbuild /m) -- so one per 4 GB of RAM. Suites that
# built before mostly only run (a warm run): half the cores then, measured
# 2026-10-30 at 110 s against 138 s with seven. Warm is every suite having a
# time from the last run, every CMake suite its build dir, and no source under
# dil\ newer than that run: a changed header recompiles everything, however
# many suites have built before. (Half the cores of full rebuilds ran 32 GB out
# of compiler heap and left cl.exe hung, 2026-11-09.)
$ramGB    = (Get-CimInstance Win32_ComputerSystem).TotalPhysicalMemory / 1GB
$coldJobs = [Math]::Max(1, [Math]::Min([int][Math]::Floor($ramGB / 4), [int]$env:NUMBER_OF_PROCESSORS))
$built    = @($jobList | Where-Object { $prevTimes.ContainsKey($_.Suite) -and
                ($_.Kind -ne 'cmake' -or (Test-Path (Join-Path $_.Argv[4] 'CMakeCache.txt'))) }).Count
$dilChanged = -not (Test-Path $timesFile)
if (-not $dilChanged) {
    $lastRun    = (Get-Item $timesFile).LastWriteTimeUtc
    $dilChanged = $null -ne (Get-ChildItem (Join-Path $root 'dil') -Recurse -File -Include *.h, *.hpp, *.c, *.cpp, *.mm, *.dil |
        Where-Object { $_.LastWriteTimeUtc -gt $lastRun } | Select-Object -First 1)
}
$warm     = $jobList.Count -gt 0 -and $built -ge [Math]::Ceiling($jobList.Count * 0.9) -and -not $Rebuild -and -not $dilChanged
if ($Jobs -lt 0) {
    $Jobs = if ($warm) { [Math]::Max($coldJobs, [int][Math]::Floor([int]$env:NUMBER_OF_PROCESSORS / 2)) } else { $coldJobs }
}
$cap = if ($Jobs -gt 0) { $Jobs } else { [int]::MaxValue }
# Shared builds at once: each is a whole library compiled with every core, far
# heavier than a suite. One per 8 GB of RAM; one with nothing to do ends at once.
$keyCap = [Math]::Max(1, [int][Math]::Floor($ramGB / 8))

# The longest first, as last time measured them, so the run does not end on one
# long suite started late; one with no time yet (new, or never run) before
# them all. Ties, and a first run, keep the order above: CMake suites, then the
# list.
$i = 0
foreach ($job in $jobList) { $job | Add-Member -Force NoteProperty Order $i; $i++ }
$sorted = @($jobList | Sort-Object @{ Expression = { if ($prevTimes.ContainsKey($_.Suite)) { $prevTimes[$_.Suite] } else { [double]::MaxValue } }; Descending = $true },
                                   @{ Expression = { $_.Order }; Descending = $false })
$jobList.Clear()
$sorted | ForEach-Object { $jobList.Add($_) }

# Runs $items (each with Argv and Log, as a suite job) $limit at a time, waiting
# for all: the steps before the suites.
function Invoke-DilPool($items, [int] $limit) {
    $queue = New-Object System.Collections.Generic.Queue[object]
    $items | ForEach-Object { $queue.Enqueue($_) }
    $live = New-Object System.Collections.Generic.List[object]
    try {
        while ($queue.Count -or $live.Count) {
            while ($queue.Count -and $live.Count -lt $limit) {
                $it = $queue.Dequeue()
                Start-Suite $it
                $live.Add($it)
            }
            $left = @($live | Where-Object { -not $_.Process.HasExited })
            if ($left.Count -eq $live.Count) { Start-Sleep -Milliseconds 100; continue }
            $live | Where-Object { $_.Process.HasExited } | ForEach-Object { $_.Process.WaitForExit() }
            $live.Clear()
            $left | ForEach-Object { $live.Add($_) }
        }
    } finally {
        foreach ($it in $live) {
            if (-not $it.Process.HasExited) { & taskkill.exe /T /F /PID $it.Process.Id 2>&1 | Out-Null }
        }
    }
}

# The builds the CMake suites share (dil/cmake/dil_shared_support.cmake): every
# suite is configured first, side by side, which writes the keys it wants; each
# key is then built once, as a job of its own that starts before the suites, and
# a CMake suite starts only once its keys are built -- rather than the first of a
# key building it while the others of that key wait, a job slot held each. The
# script suites need none of them and start beside the key builds. A key build
# that fails is left for its suites to report, building it again.
$keyJobs = New-Object System.Collections.Generic.List[object]
$cmakeJobs = @($jobList | Where-Object { $_.Kind -eq 'cmake' })
if ($cmakeJobs.Count) {
    $pw = [System.Diagnostics.Stopwatch]::StartNew()
    foreach ($job in $cmakeJobs) {
        $job | Add-Member -Force NoteProperty CfgLog ($job.Log -replace '\.log$', '.configure.log')
        $job | Add-Member -Force NoteProperty Needs @()
    }
    $cfg = @($cmakeJobs | ForEach-Object {
        [pscustomobject]@{ Argv = @($_.RerunArgv[0..4]) + '-ConfigureOnly'; Log = $_.CfgLog; Job = $_ } })
    Invoke-DilPool $cfg ([int]$env:NUMBER_OF_PROCESSORS)
    foreach ($c in $cfg) {
        $c.Job.Needs = @(if (Test-Path $c.Log) {
            Get-Content $c.Log | Select-String '^dil-shared-key: (\S+)' | ForEach-Object { $_.Matches[0].Groups[1].Value } })
    }
    foreach ($k in @($cmakeJobs | ForEach-Object { $_.Needs } | Select-Object -Unique)) {
        $keyJobs.Add([pscustomobject]@{ Suite = "shared $k"; Kind = 'key'; Key = $k; Lane = ''; Needs = @()
            Argv = @((Join-Path $PSScriptRoot 'harness\cmake-suite.ps1'), '-Key', $k)
            Log  = (Join-Path $logs "shared-$k.log") })
    }
    Write-Host ("{0} CMake suites configured, {1:N0}s; {2} shared builds to make first" -f
        $cfg.Count, $pw.Elapsed.TotalSeconds, $keyJobs.Count)
}
Write-Host ("{0} suites, {1}{2}; logs in {3}" -f $jobList.Count,
    $(if ($Jobs -gt 0) { "$Jobs at a time" } else { 'all at once' }),
    $(if ($PSBoundParameters.ContainsKey('Jobs')) { '' } elseif ($warm) { ' (built before)' } else { '' }), $logs)
Write-Host ''
$rows | ForEach-Object { Write-SuiteLine $_ }   # the skipped and missing ones, already known

$sweep   = [System.Diagnostics.Stopwatch]::StartNew()
$pending = New-Object System.Collections.Generic.List[object]
$keyJobs | ForEach-Object { $pending.Add($_) }
$jobList | ForEach-Object { $pending.Add($_) }
$keysDone = New-Object System.Collections.Generic.HashSet[string]
$running = New-Object System.Collections.Generic.List[object]
$jobRows = @{}
try {
    while ($pending.Count -or $running.Count) {
        # Start what the cap allows; one 'serial' suite at a time.
        $i = 0
        while ($i -lt $pending.Count -and $running.Count -lt $cap) {
            $job = $pending[$i]
            if ($job.Lane -and @($running | Where-Object { $_.Lane -eq $job.Lane }).Count) { $i++; continue }
            if ($job.Needs -and @($job.Needs | Where-Object { -not $keysDone.Contains($_) }).Count) { $i++; continue }
            if ($job.Kind -eq 'key' -and @($running | Where-Object { $_.Kind -eq 'key' }).Count -ge $keyCap) { $i++; continue }
            $pending.RemoveAt($i)
            Start-Suite $job
            $running.Add($job)
        }

        # A job past its time is stopped, and reaped below as a failure: suites
        # waiting on a shared build that never ends would otherwise never start,
        # and the run would never reach its totals.
        if ($JobTimeout -gt 0) {
            foreach ($job in @($running | Where-Object { -not $_.Process.HasExited -and $_.Watch.Elapsed.TotalSeconds -gt $JobTimeout })) {
                $job.TimedOut = $true
                & taskkill.exe /T /F /PID $job.Process.Id 2>&1 | Out-Null
            }
        }

        $done = @($running | Where-Object { $_.Process.HasExited })
        foreach ($job in $done) {
            $job.Process.WaitForExit()
            $job.Watch.Stop()
            $job.Reaped = $true
            if ($job.Kind -eq 'key') {
                # Not a suite: no row. Done either way; its suites build it again if it failed.
                [void]$keysDone.Add($job.Key)
                $ok = $job.Process.ExitCode -eq 0 -and -not $job.TimedOut
                Write-Host ('{0} {1,7:N1}s  {2}{3}' -f $(if ($ok) { 'made' } else { 'FAIL' }), $job.Watch.Elapsed.TotalSeconds,
                    $job.Suite, $(if ($ok) { '' } elseif ($job.TimedOut) { "  (timed out, left to its suites; log: $($job.Log))" } else { "  (left to its suites; log: $($job.Log))" })) -ForegroundColor DarkGray
                continue
            }
            $lines = if (Test-Path $job.Log) { @(Get-Content $job.Log) } else { @() }
            $r = if ($job.TimedOut) { @("timed out after $JobTimeout s", 0, 1) } else { Read-Result $job $lines $job.Process.ExitCode }
            $row = Add-Row $job.Suite $r[0] $r[1] $r[2] $job.Watch.Elapsed.TotalSeconds $job.Log
            $jobRows[$job.Suite] = $row
            Write-SuiteLine $row
            if ($row.Failed -gt 0 -and -not $verboseRun) {
                Write-Host "       log: $($job.Log)" -ForegroundColor DarkGray
                # The checks that failed, wherever they are in the log: a CMake suite's
                # tail is ctest's summary, which names the test but not what it said
                # (a flake once left nothing else, its log since deleted).
                $lines | Where-Object { "$_" -match '^(FAIL!  :|\s+Loc: \[)' } | Select-Object -First 16 |
                    ForEach-Object { Write-Host "       $_" -ForegroundColor DarkGray }
                $lines | Select-Object -Last 20 | ForEach-Object { Write-Host "       $_" -ForegroundColor DarkGray }
            }
        }
        if ($done.Count) {
            # By the flag, not List.Remove: PSObject equality is no help with [pscustomobject]s.
            $left = @($running | Where-Object { -not $_.Reaped })
            $running.Clear()
            $left | ForEach-Object { $running.Add($_) }
        } else {
            Start-Sleep -Milliseconds 200
        }
    }
} finally {
    # Ctrl+C, or this script failing: take the suites still running down with it.
    foreach ($job in $running) {
        if (-not $job.Process.HasExited) { & taskkill.exe /T /F /PID $job.Process.Id 2>&1 | Out-Null }
    }
}
$sweep.Stop()

# ---------------------------------------------------------------------------
# -Device: each CMake suite's own targets on the phone, one at a time.
# ---------------------------------------------------------------------------
if ($Device) {
    foreach ($job in ($jobList | Where-Object { $_.Kind -eq 'cmake' -and $jobRows[$_.Suite].Result -eq 'ran' })) {
        $names = [regex]::Matches((Get-Content -Raw (Join-Path $job.Dir 'CMakeLists.txt')), 'dil_add_test\(\s*(\S+)') |
            ForEach-Object { $_.Groups[1].Value }
        foreach ($n in $names) {
            Write-Host "--- $($job.Suite) :: $n (device) ---" -ForegroundColor DarkCyan
            & (Join-Path $root 'tests\dil-test-device.ps1') -Project $job.Dir -Target $n -Serial $Serial
            Add-Row "$($job.Suite) :: $n" 'device' 0 ([Math]::Max($LASTEXITCODE, 0)) | Out-Null
        }
    }
}

# ---------------------------------------------------------------------------
# -Verbose: every failed suite again, alone, with its whole output here.
# ---------------------------------------------------------------------------
if ($verboseRun) {
    foreach ($job in ($jobList | Where-Object { $jobRows[$_.Suite].Failed -gt 0 })) {
        $row = $jobRows[$job.Suite]
        Write-Host ''
        Write-Host "=== $($job.Suite) (again, alone) ===" -ForegroundColor Cyan
        $ErrorActionPreference = 'Continue'
        $out = @()
        & $psExe -NoProfile -ExecutionPolicy Bypass -File @($job.RerunArgv) 2>&1 |
            ForEach-Object { $line = "$_"; $out += $line; Write-Host $line }
        $code = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        $r = Read-Result $job $out $code
        $row.Rerun = if ($r[2] -gt 0) { 'failed' } else { 'passed' }
        if ($row.Rerun -eq 'passed') {
            Write-Host "$($job.Suite) passed alone: it failed only beside the other suites" -ForegroundColor Yellow
        }
    }
}

# ---------------------------------------------------------------------------
# Totals; the whole table goes to build\dt-logs\summary.txt.
# ---------------------------------------------------------------------------
# Format-Table -AutoSize measures the host's window width, which a
# non-interactive/redirected run (this script is often piped to a log) has
# none of -- it then silently prints nothing at all. Out-String -Width forces
# a wide render regardless.
foreach ($row in $rows) { if ($row.Seconds -gt 0) { $prevTimes[$row.Suite] = $row.Seconds } }
try { $prevTimes | ConvertTo-Json | Set-Content -Path $timesFile -Encoding UTF8 } catch { }

$columns = @('Suite', 'Result', 'Passed', 'Failed', 'Seconds') + @(if ($verboseRun) { 'Rerun' })
$summary = Join-Path $logs 'summary.txt'
($rows | Format-Table -Property ($columns + 'Log') -AutoSize | Out-String -Width 400) | Set-Content -Path $summary -Encoding UTF8

$bad     = @($rows | Where-Object { $_.Failed -gt 0 })
$skipped = @($rows | Where-Object { $_.Result -like 'skip*' }).Count
$checksP = ($rows | Measure-Object -Property Passed -Sum).Sum
$checksF = ($rows | Measure-Object -Property Failed -Sum).Sum
Write-Host ''
if ($bad.Count) {
    Write-Host 'failed:' -ForegroundColor Red
    ($bad | Format-Table -Property $columns -AutoSize | Out-String -Width 200) -split "`r?`n" |
        Where-Object { $_.Trim() } | ForEach-Object { Write-Host "  $_" }
}
Write-Host ("{0} suites: {1} passed, {2} failed, {3} skipped; checks {4} passed, {5} failed; {6:N0}s (table: {7})" -f
    $rows.Count, ($rows.Count - $bad.Count - $skipped), $bad.Count, $skipped, $checksP, $checksF,
    $sweep.Elapsed.TotalSeconds, $summary) -ForegroundColor $(if ($bad.Count) { 'Red' } else { 'Green' })
exit ([Math]::Min([int]$checksF, 127))

