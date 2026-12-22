# 12. Testing and tooling

## `dil::test` — QtTest and Qt Quick Test in one

`dil/test` is a static library an app never links. It mirrors the two Qt
frameworks you know.

### Plain C++ tests (QtTest / GoogleTest)

```cpp
DIL_TEST(Json, parses_int64)
{
    dil::json::Value v = dil::json::parse("42");
    VERIFY(v.is_int());
    COMPARE(v.as_int64(), 42LL);       // fails the test and stops it
}
```

| QtTest | `dil::test` |
| --- | --- |
| `QVERIFY`, `QCOMPARE` (return on failure) | `VERIFY`, `COMPARE` (stop the test) |
| (none / `QVERIFY2`) | `EXPECT`, `EXPECT_COMPARE` (report and carry on) |
| `QTEST_MAIN`, `void testFoo()` slots | `DIL_TEST(Suite, name)` |
| data-driven `_data()` functions | rows (in `TestCase`) |
| `QSignalSpy` | `SignalSpy { target: c; signalName: "bumped" }` in a `TestCase` (`count`, `signalArguments`, `wait(ms)` on the virtual clock) |
| `qFuzzyCompare` | `fuzzyCompare(a, b, delta)`; `ignoreWarning(...)` too, inside a `TestCase` |

`compat/qtest.h` and `compat/gtest.h` map Qt's and GoogleTest's names onto the
same checks, so ported tests need few edits. `dil::test::show(v)` prints a
failing value (scalars, strings, containers, `dil::Color`, `dil::Rect`, anything
with `dump()`); write `dil_show(v)` beside your own type.

### Driving a screen headless (Qt Quick Test's `TestCase`, from C++)

```cpp
DIL_TEST(Counter, tap_increments)
{
    dil::test::ScreenOptions opts;  // C++17: no designated initialisers
    opts.width  = 400;
    opts.height = 800;
    dil::test::Screen<ui::Counter> s(opts);
    s.settle();                     // frames until nothing moves
    s.tap("#incButton");            // dilc's id table
    s.advance(300ms);               // a virtual clock
    COMPARE(s->count(), 1);         // the generated class, typed
}
```

- Selectors: `#id`, `role:`, `name:`, `text:`, and by type + property
  (`Button{text='OK'}`) or combinators (`#list > Label:nth(3)`). Actions: `tap`,
  `swipe`, `key`, `type`, `back` — delivered exactly as `dil::input` delivers a
  real touch. Inside a `TestCase`, typed element handles are targets too
  (`tap(c.incButton)`), and Qt Quick Test's names (`mouseClick`, `keyPress`,
  `touchEvent`, `keySequence`) work; see `dil/test/proof/g1/spy.test.dil`.
- The full app-author guide is [`docs/TESTING.md`](../../../../docs/TESTING.md).
- `grab()` renders the screen (or one item) offscreen and compares with a stored
  PNG:

```cpp
VERIFY(s.grab().matches("golden/counter_1.png"));
```

A mismatch writes `<name>.actual.png` and `<name>.diff.png` beside the golden and
names them. The runner's `-update-goldens` rewrites goldens for a change that is
meant to change the picture — review the new file like any other diff.

### In DIL: `TestCase`

Qt Quick Test's `TestCase` has a direct counterpart:

```dil
CounterTest : TestCase {
    property int count: 0

    function test_increment() {
        count = count + 1
        compare(count, 1)
    }

    rows test_add {
        row "zero" { a: 0;  want: 1 }
        row "neg"  { a: -2; want: -1 }
    }
    function test_add(a: int, want: int) {
        count = count + a
        compare(count, want)
    }
}
```

`verify`, `compare`, `tryCompare`, `wait`, `skip`, `fail` and the actions (`tap`,
`swipe`, `keyClick`, `type`, `back`, by selector string) are ordinary names built
into the `TestCase` component. `init()`/`cleanup()` run around each `test_*`;
`initTestCase()`/`cleanupTestCase()` once per file, on the **one instance a
TestCase keeps for its life** (Qt Quick Test's own rule, not a fresh fixture per
test). `rows` replaces `_data()` functions.

## Building and running

```cmake
include(path/to/dil/CMakeLists.txt)
include(path/to/dil/test/dil_test.cmake)

dil_add_test(counter_test
    SOURCES counter_test.cpp             # plain C++ tests
    DIL     counter.dil counter.test.dil # screens under test / TestCase files
    LIBS    dil::net)                    # whatever the tests call
```

- Registers with `ctest` under label `dil`: `ctest -L dil`.
- `tests/dil-test.ps1` finds every `dil_add_test()` project, builds and
  `ctest`s each on the desktop, and prints one summary table.
- **On the phone:** a suite with no JNI and no `grab()` is a plain executable:
  `tests/dil-test-device.ps1 -Project <dir> -Target counter_test` cross-builds
  for arm64, pushes to `/data/local/tmp`, runs via `adb shell` (no install). A
  suite needing JNI (`dil::bt`, the Android net backend, IME, FileProvider) or a
  GL surface (`grab()`) uses `dil_android_test_apk()` for a real activity
  (`dil/test/android/AndroidManifest.example.xml` is a starting manifest).
- Known gaps: running a `TestCase` visibly inside the preview window is planned,
  not built (a suite runs headless today).
- `-repeat` / `-shuffle` work for most suites; a few have disclosed limits
  (global state such as the image cache).

## The desktop preview as a development tool

(See chapter 2 for the basics.)

| Task | How |
| --- | --- |
| run a screen | `.\tools\preview.ps1 -Project samples\notes` / `-Project ..\myapp` |
| pick a component / list | `preview.ps1 StatCard` / `--list` |
| a device preset, orientation, zoom | panel, or `--device 1 --zoom 0.4` |
| dark, font scale | `--dark`, `--font-scale 1.3` |
| keep `persist` values | `--settings file` |
| screenshot | F12, or `--shot out.bmp` (and `--shot-delay secs`) |
| scripted input | `--tap x,y`, `--swipe x1,y1,x2,y2,ms`, `--wtap` for a second window |
| inspector dump | `--dump-inspect` |
| no panel (see just the screen) | `--no-panel` |
| hot reload | save the `.dil`; F5 for "reload now" |

Coordinates for `--tap` are **true device pixels** — larger than the `--shot`
bitmap; divide by the zoom.

Hot reload keeps every settable property (by name and type; enums by name,
structs field by field) and each `ScrollView`'s offset (if it has an `id`).
Derived properties are recomputed. Compile errors show as an overlay over the last
good screen.

Traps noted in practice:

- A tap right after a `StackView` push can be lost during the slide; put a
  `--swipe` spacer before it.
- The preview's panel is a second DIL screen in the same process: the
  inspector's measure/arrange counts include the panel's (`--no-panel` shows the
  screen's own).
- The phone dozes quickly on some devices — wake it (`KEYCODE_WAKEUP`) before
  `adb` taps and screenshots.
- Some phone ROMs (MIUI) restrict installs; `adb install -r out\<app>.apk` may
  work where `build.ps1 -Install` doesn't.

## Compiler diagnostics

`dilc` reports with `file:line:col`, uses **did-you-mean** for names, and checks:
binding cycles, anchor cycles, layout-pass counts (`MAX_LAYOUT_PASSES`), types,
`reads()` correctness, duplicate assignments, reserved names, and unsupported
SVG constructs. Warnings for ignored properties (e.g. `width` overridden by
anchors). An imported file's errors are reported with the real file's line/column.

Handy flags: `--emit-to dir` (see generated C++), `--dump-schema` (the element
schema; used to audit a QML app), `--extract-strings`, `--compile-catalog`,
`--registry`, `--requests`, `--dump-req`, `--dump-qry`, `--no-app-font`.

## Size and cost

The runtime is built `-fno-exceptions -fno-rtti -fno-unwind-tables`;
`std::string` is handled by one TU that explicitly instantiates `basic_string`
so the exception-carrying libc++ archive member is never linked (an `nm` check
guards it). `tools/size-report.ps1` breaks the bill down. Rough numbers: blank
app ≈ 230 KB APK; each module (`SQL`, PDFium, net, JSON) is opt-in.

## Versioning

`DIL 1.0` is stamped in `dil/dil_version.h` and read by the runtime and `dilc`.
See "Versions and the generated API" in the reference for what a program may rely
on from one DIL to the next.
