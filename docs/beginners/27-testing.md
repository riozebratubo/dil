# 27. Testing: dil::test

**Module:** `dil/test` — a test framework for your C++, your screens and
their pictures, in the spirit of the usual test frameworks. Tests run on your computer, with no
phone and no window. **Switch it on:** a test project calls `dil_add_test()`.

Tests are small programs that check your app still does what it should. You
run them after every change; when one fails, you know at once what broke.

## Three kinds of test

| | checks | written in |
| --- | --- | --- |
| a plain test | C++ logic: a parser, a calculation | C++ |
| a screen test | a screen: tap this, then that text should say 1 | C++ |
| a `TestCase` | the same, from inside DIL | `.dil` |

## A plain test

```cpp
#include "dil/test/dil_test.h"
#include "prices.h"

DIL_TEST(Prices, adds_tax)
{
    COMPARE(with_tax(100, 23), 123);      // stops the test if it differs
    VERIFY(with_tax(0, 23) == 0);         // stops the test if false
}
```

`COMPARE(actual, expected)` and `VERIFY(condition)` stop the test on failure
and print what they saw. `EXPECT` and `EXPECT_COMPARE` report and carry on.

## A screen test

Take the counter from [the first guide](01-your-first-app.md). The test
builds the screen without a window, taps the button, and checks the count:

```cpp
#include "dil/test/dil_test.h"
#include "hello.dil.h"

using namespace std::chrono_literals;

DIL_TEST(Hello, tap_counts)
{
    dil::test::ScreenOptions opts;
    opts.width  = 400;                     // dp
    opts.height = 800;
    dil::test::Screen<ui::Hello> s(opts);
    s.settle();                            // let it finish laying out

    s.tap("text:Press me");                // find by the text it shows
    s.advance(300ms);
    COMPARE(s->taps(), 1);                 // read the screen's own property
}
```

- Find things with `#id`, `text:...`, `role:...` or a type name such as
  `Button`.
- `tap`, `swipe`, `type`, `key` and `back` act as a person would.
- Time is **virtual**: `advance(300ms)` runs 300 ms of animations and timers
  instantly.

## A picture test (golden)

```cpp
VERIFY(s.grab().matches("golden/hello_1.png"));
```

draws the screen and compares it to a saved picture. When a change *should*
change the picture, run the tests with `-update-goldens` and look at the new
picture before committing it.

## A test in DIL

```dil
CounterTest : TestCase {
    property int count: 0

    function test_increment() {
        count = count + 1
        compare(count, 1)
    }
}
```

Every function whose name starts with `test_` is a test.

## Building and running

A `tests/CMakeLists.txt` next to your app:

```cmake
cmake_minimum_required(VERSION 3.22)
project(hello_tests CXX C)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/CMakeLists.txt)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/test/dil_test.cmake)

dil_add_test(hello_test
    SOURCES hello_test.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/../hello.dil)
```

Configure and build it like any CMake project and run `ctest -L dil`. In this
repository, `.\tests\dil-test.ps1` finds every such project and runs them all.

## Going further

- [Testing guide](../TESTING.md) — the whole story: selectors, goldens,
  scripting the preview, device runs, CI
- [Testing reference](../../dil/README.md#testing)

## Next

[28. Debugging](28-debugging.md)
