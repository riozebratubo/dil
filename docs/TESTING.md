# Testing a DIL app

This guide takes one small app and grows its tests step by step: a first
assertion on a C++ function, then fakes for what the app talks to, the
database, the screen driven like a finger would drive it, picture checks,
tests written in DIL itself, scripted runs of the desktop preview, the phone,
and CI. Each step adds one idea and builds on the one before, so it reads
best in order; the [cheat sheet](#cheat-sheet) at the end is for later.

Everything here is real: the app is `samples/testingguide`, its tests are
`samples/testingguide/tests`, and every snippet below comes from those files,
which build and pass (59 tests, five executables, also shuffled and repeated).
This guide goes into how to test a DIL app.

The framework itself is specified in the reference,
[`dil/README.md` → Testing](../dil/README.md#testing), and its headers under
`dil/test/` are commented in full. When this guide and `dil/test` disagree,
the code wins, so please fix the guide.

---

## Contents

0. [The app under test](#0-the-app-under-test)
1. [A first test](#1-a-first-test)
2. [More checks: rows, fixtures, messages, benchmarks](#2-more-checks-rows-fixtures-messages-benchmarks)
3. [Things the app talks to: fakes and waiting](#3-things-the-app-talks-to-fakes-and-waiting)
4. [The database](#4-the-database)
5. [The screen, driven headless](#5-the-screen-driven-headless)
6. [Pictures: golden screenshots](#6-pictures-golden-screenshots)
7. [Tests written in DIL: `TestCase`](#7-tests-written-in-dil-testcase)
8. [Routes, requests and other declared files](#8-routes-requests-and-other-declared-files)
9. [Scripting the desktop preview](#9-scripting-the-desktop-preview)
10. [Running everything](#10-running-everything)
11. [On the phone](#11-on-the-phone)
12. [CI](#12-ci)
13. [When a test fails](#13-when-a-test-fails)
14. [Cheat sheet](#cheat-sheet)

---

## 0. The app under test

**Splitter** splits a bill. You type the amount, pick how many people pay and
the tip, and it shows what each person owes; **Save** stores the bill in a
SQLite database.

| empty | filled in (10.00, 3 people, 15 %) | dark |
| --- | --- | --- |
| ![Splitter, empty](images/testing/splitter_empty.png) | ![Splitter, filled in](images/testing/splitter_filled.png) | ![Splitter, dark](images/testing/splitter_dark.png) |

(These three pictures are the suite's own goldens from step 6. The tests
make them headless, with no window and no phone.)

```
samples/testingguide/
├── CMakeLists.txt        dil_app(): the app, as any DIL app
├── main.cpp              where the database goes, then app.run<ui::Splitter>()
├── splitter.dil          the screen
├── bills.qry             every SQL statement the app runs
├── src/
│   ├── split.h/.cpp      the arithmetic: parse, compute, format
│   ├── rates.h/.cpp      currency conversion through an interface (step 3)
│   └── app_state.h/.cpp  the saved bills: opens the database, runs bills.qry
└── tests/
    ├── CMakeLists.txt    the tests: a desktop CMake project of its own
    ├── split_test.cpp    steps 1–2
    ├── rates_test.cpp    step 3
    ├── history_test.cpp  step 4
    ├── screen_test.cpp   steps 5–6
    ├── splitter.test.dil step 7
    └── golden/           the pictures step 6 compares with
```

The way the app is cut up is what makes it testable, so it's worth a look
before any test. The screen holds no arithmetic of its own: it calls C++ for
the share and for saving.

```dil
// splitter.dil (abridged)
native {
#include "split.h"
#include "app_state.h"
}

Splitter : Item {
    id: app

    property string amount: ""
    property int    people: 2
    property int    tip:    10
    property int    saved:  0
    property string status: ""

    // What each person pays, or "" while the amount is not one.
    property string share: app.shareText(app.amount, app.people, app.tip)

    signal billSaved(count: int)

    function shareText(amount: string, people: int, tip: int) -> string reads() native {
        return split::share_text(amount, people, tip);
    }

    function saveBill() native {
        const int n = app::save_bill(self.amount(), self.people(), self.tip());
        if (n < 0)
        {
            self.set_status(app::last_error());
            return;
        }
        self.set_status(std::string());
        self.set_saved(n);
        self.emit_billSaved(n);
    }

    Component.onCompleted: { app.openDatabase() }

    ApplicationWindow {
        ...
            TextField { id: amountField; placeholderText: dTr("Bill amount"); text <=> app.amount }
            SpinBox   { id: peopleBox; from: 1; to: 20; value <=> app.people }
            SpinBox   { id: tipBox; from: 0; to: 30; stepSize: 5; value <=> app.tip }
            Label     { id: shareLabel; text: app.share == "" ? dTr("Enter the bill") : app.share }
            Button    { id: saveButton; text: dTr("Save"); enabled: app.share != ""
                        onClicked: { app.saveBill() } }
            Label     { id: savedLabel; text: app.saved == 0 ? "" : dTr("%1 bill(s) saved").arg(app.saved) }
            Label     { id: statusLabel; text: app.status }
        ...
    }
}
```

That split gives three layers, and each one has its own kind of test:

| layer | what's in it | how it's tested | step |
| --- | --- | --- | --- |
| plain C++ (`split`, `rates`) | rules, arithmetic, protocols | `DIL_TEST`, no DIL runtime at all | 1–3 |
| storage (`app_state`, `bills.qry`) | what's saved and read back | `DIL_TEST` on `:memory:` | 4 |
| the screen (`splitter.dil`) | what the user sees and does | `Screen<ui::Splitter>` from C++, or a `TestCase` in DIL | 5–7 |

Most of the tests go in the first row. They're the fastest (the 27 in
`split_test` run in about 0.2 s), they don't break when the layout changes,
and when one fails it points at one function. Test the screen for what only
the screen does: the bindings, the two-way links, what's enabled when, what a
tap does. Use pictures for what only pixels show.

> **The rule this comes from.** In DIL, a binding can only call a native
> function that declares what it `reads(...)`, and that function is `const`.
> Moving logic into a C++ function the screen calls is therefore the normal
> DIL style, not just something you do for tests. Write it that way from the
> start and the tests follow.

---

## 1. A first test

### The test project

Tests are a **separate desktop CMake project** next to the app. They're never
part of the APK; an app links none of `dil/test`.

```cmake
# samples/testingguide/tests/CMakeLists.txt
cmake_minimum_required(VERSION 3.22)
project(testingguide_tests CXX C)

get_filename_component(APP  "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(REPO "${APP}/../.." ABSOLUTE)

# dilc and dil_add_ui(), as any app has them; it includes dil_test.cmake too.
include("${REPO}/dil/CMakeLists.txt")

dil_add_test(split_test
    SOURCES  split_test.cpp "${APP}/src/split.cpp"
    INCLUDES "${APP}/src")
```

`dil_add_test()` makes one executable. It links `dil_test` (the checks and
the runner), `dil_test_main` (a `main()` that runs them) and, for a test with
no `.dil`, `dil_test_base`: no-op stand-ins for the bits of the runtime the
core needs (`dil::log`, `dil::after`/`post`). It's registered with `ctest`
under the label `dil`, with the test's **source directory** as its working
directory. Step 6 depends on that.

The options, from `dil/test/dil_test.cmake`:

| argument | what for |
| --- | --- |
| `SOURCES` | the test `.cpp` files and the app code they test |
| `LIBS`, `INCLUDES`, `DEFINES` | as their CMake namesakes |
| `LABELS`, `ARGS` | extra ctest labels; the command line ctest runs it with |
| `DIL` | `.dil` files: screens to drive (step 5) and `TestCase` files (step 7). Links the real runtime |
| `DIL_NAMESPACE`, `DIL_STYLE` | as `dil_add_ui()`'s (`ui` and `material` by default) |
| `ACCESSIBILITY` | keep `Accessible.*`, for `role:` and `name:` selectors |
| `ROUTES`, `LINKS` | a `.nav` file and its link prefixes (step 8) |
| `IMAGE_WEBP`, `IMAGE_AVIF`, `IMAGE_HEIC` | as `dil_app()`'s |
| `NO_MAIN` | your sources have their own `main()` calling `dil::test::run()` |

### The test

```cpp
// tests/split_test.cpp
#include "dil/test/dil_test.h"

#include "split.h"

DIL_TEST(Split, even_split)
{
    const split::Split s = split::compute({ 1200, 2, 10 });   // 12.00, two people, 10 %
    COMPARE(s.tip_cents, 120);
    COMPARE(s.total_cents, 1320);
    COMPARE(s.shares.size(), 2u);
    COMPARE(s.shares[0], 660);
    COMPARE(s.shares[1], 660);
}
```

`DIL_TEST(Suite, name)` registers a test; there's no list to keep. `COMPARE`
prints both values when they differ and stops the test.

### Building and running it

```powershell
cmake -S samples/testingguide/tests -B build/testingguide-tests -A x64
cmake --build build/testingguide-tests --config Release
ctest --test-dir build/testingguide-tests -C Release -L dil --output-on-failure
```

…or, for every suite in the repository at once (or just this one),
`tests/dil-test.ps1` ([step 10](#10-running-everything)):

```powershell
.\tests\dil-test.ps1 -Suites samples\testingguide\tests
```

Each executable is a complete runner, so you can run it directly as well:

```text
> build\testingguide-tests\Release\split_test.exe Split/even_split
********* Start testing of split_test *********
Config: Using DIL Test 1.0
PASS   : Split::even_split()
Totals: 1 passed, 0 failed, 0 skipped, 0ms
********* Finished testing of split_test *********
```

The arguments are filters (globs) and options; `-help` lists them all:

| | |
| --- | --- |
| `Suite/name`, `Suite/*`, `name` | run what matches; `Suite/name:tag` runs one data row; `-Suite/name` excludes |
| `-functions`, `-datatags` | list the tests (with their rows) instead of running them |
| `-silent`, `-v1`, `-v2` | failures only; also each test's start; also every passing check |
| `-o file,format` | results to a file (`-` is stdout) as `txt`, `junit`, `tap` or `json`; repeat for several |
| `-repeat n`, `-shuffle`, `-seed n` | run n times; in random order; in that order again |
| `-maxwarnings n` | how many log lines to print (2000; 0 for no limit) |
| `-update-goldens` | write picture checks' grabs as the new goldens (step 6) |
| `-layout-check` | check every incremental layout pass against a full one (step 13) |
| `-iterations`, `-median`, `-minimumtotal` | benchmark tuning (step 2) |

The exit code is the number of failed tests (127 at most), so a script or CI
only has to look at it.

---

## 2. More checks: rows, fixtures, messages, benchmarks

### Stop, or carry on

```cpp
DIL_TEST(Split, uneven_split_hands_out_the_odd_cents)
{
    const split::Split s = split::compute({ 1000, 3, 10 });   // 11.00 between three
    COMPARE(s.total_cents, 1100);
    // A vector compares element by element, and prints whole when it fails.
    COMPARE(s.shares, (std::vector<int64_t>{ 367, 367, 366 }));
}

DIL_TEST(Split, shares_always_add_up)
{
    for (int people = 1; people <= 12; ++people)
        for (int tip = 0; tip <= 30; tip += 5)
        {
            const split::Split s = split::compute({ 9999, people, tip });
            int64_t sum = 0;
            for (int64_t share : s.shares)
                sum += share;
            // EXPECT_ carries on, so one run reports every combination that is off.
            EXPECT_COMPARE(sum, s.total_cents);
            EXPECT_LE(s.shares.front() - s.shares.back(), 1);
        }
}
```

| stops the test (`return`) | reports and carries on |
| --- | --- |
| `VERIFY(cond)`, `VERIFY2(cond, msg)` | `EXPECT(cond)`, `EXPECT2(cond, msg)` |
| `COMPARE(actual, expected)` | `EXPECT_COMPARE(actual, expected)` |
| `COMPARE_NEAR(a, b, eps)` | `EXPECT_NEAR(a, b, eps)` |
| `COMPARE_LT/LE/GT/GE/NE(a, b)` | `EXPECT_LT/LE/GT/GE/NE(a, b)` |
| `TRY_VERIFY(cond)`, `TRY_COMPARE(a, b)` (+`_TIMEOUT`) (step 3) | |
| `SKIP(why)`, `FAIL(msg)` | `EXPECT_FAIL(row, why)`: the next check is a known failure |
| | `EXPECT_LOG(level, regex)`, `EXPECT_LOG_TEXT(level, text)`: a log line must come |

The stopping checks `return`, so they only work in a function returning
`void`. A helper that checks something can be followed by
`if (dil::test::failed()) return;`. Each check also has a `DIL_`-prefixed name
(`DIL_COMPARE`, …); define `DIL_TEST_PREFIXED_ONLY` if the short names clash
with something.

`COMPARE` compares what it's given sensibly: strings by content (a
`const char*` against a `std::string` too), integers across signedness,
floating point **fuzzily** (as is usual), and containers element
by element. That's why `COMPARE(s.shares.size(), 2u)` and
`COMPARE(split::format_cents(x), "12.00")` need no casts.

### Data rows

The same test over a table of inputs: each row is a braced initialiser of a
struct with a `tag`, and the body sees it as `row`.

```cpp
struct ParseRow
{
    const char* tag;
    const char* text;
    bool        ok;
    int64_t     cents;
};

DIL_TEST_ROWS(Split, parse_amount, ParseRow,
              { "whole", "12", true, 1200 },
              { "one decimal", "12.5", true, 1250 },
              { "comma", "12,50", true, 1250 },
              { "spaces", "  7.05 ", true, 705 },
              { "empty", "", false, 0 },
              { "three decimals", "1.234", false, 0 },
              { "negative", "-5", false, 0 },
              { "separator only", ".", false, 0 })
{
    int64_t cents = -1;
    COMPARE(split::parse_amount(row.text, cents), row.ok);
    if (row.ok)
        COMPARE(cents, row.cents);
}
```

Each row is reported and filtered on its own (`split_test "Split/parse_amount:comma"`),
and `-datatags` lists them:

```text
Split/parse_amount:whole
Split/parse_amount:one decimal
Split/parse_amount:two decimals
Split/parse_amount:comma
```

### Fixtures

When several tests start from the same state, derive from
`dil::test::Fixture`. `init()` runs before each test and `cleanup()` after it,
even after a failure; the static `initSuite()`/`cleanupSuite()` run once
around the whole group.

```cpp
struct BigBill : dil::test::Fixture
{
    split::Bill bill;
    void init() override { bill = { 123456, 7, 15 }; }
};

DIL_TEST_F(BigBill, tip_rounds_half_up)
{
    // 1234.56 * 15 % = 185.184 -> 185.18
    COMPARE(split::compute(bill).tip_cents, 18518);
}
```

A check that fails inside `init()` skips the body: the test is reported as
failed and `cleanup()` still runs. Step 4 relies on that to stop on a database
that didn't open. Plain `DIL_TEST`s can get the same hooks with
`DIL_TEST_SUITE_HOOKS(Suite, init_suite, cleanup_suite, init, cleanup)`.

### Saying what a value was

A failing check prints its values through `dil::test::show(v)`. It already
handles scalars, strings, enums, pointers, optionals, pairs, tuples,
containers, `dil::Color`, `dil::Rect`, and anything with a `dump()` or
`to_string()`. For a type of your own, write `dil_show` **in the type's own
namespace**; `show()` finds it by argument-dependent lookup.

```cpp
namespace split {
std::string dil_show(const Split& s)
{
    return "Split{tip " + format_cents(s.tip_cents) + ", total " + format_cents(s.total_cents) + ", shares " +
           dil::test::show(s.shares) + "}";
}
} // namespace split

DIL_TEST(Split, a_message_that_says_what_it_was)
{
    const split::Split s = split::compute({ 999, 2, 0 });
    VERIFY2(s.shares.front() - s.shares.back() <= 1, "uneven: " + dil::test::show(s));
    COMPARE(dil::test::show(s), "Split{tip 0.00, total 9.99, shares [500, 499]}");
}
```

A real failure (this one is from step 7, before its expectation was fixed)
reads:

```text
FAIL!  : SplitterTest::test_typing() Compared values are not the same
   Actual   (sp.share)                : "5.50 for 1, 5.49 for 1"
   Expected ("5.49 for 1, 5.48 for 1"): "5.49 for 1, 5.48 for 1"
   Loc: [splitter.test.dil(62)]
```

### Benchmarks

`DIL_BENCH` is a test whose `DIL_BENCH_LOOP` body is repeated until the
timing is stable:

```cpp
DIL_BENCH(Split, compute_many)
{
    int64_t sink = 0;
    DIL_BENCH_LOOP
    {
        for (int i = 1; i <= 100; ++i)
            sink += split::compute({ 1000 + i, i % 9 + 1, 10 }).total_cents;
    }
    VERIFY(sink > 0);
}
```

```text
RESULT : Split::compute_many():
     6517 ns per iteration (total: 23,499,600 ns, iterations: 3,606, samples: 5)
PASS   : Split::compute_many()
```

A benchmark passes unless one of its checks fails; it's there to give you a
number to compare, not to set a limit.

---

## 3. Things the app talks to: fakes and waiting

Sooner or later the code you test waits on something: a server, a
Bluetooth device, a worker thread. There are two things to get right: how
to **replace** the something, and how to **wait** for its answer.

### Put an interface where the outside world is

Splitter converts a total into another currency. The `Converter` holds the
logic worth testing (a cache, error text, rounding), and the server is
behind an interface of the app's own:

```cpp
// src/rates.h
namespace rates {

class Source
{
public:
    virtual ~Source() = default;

    // Asks for how many units of `code` one unit of the bill's currency buys.
    // `done` is called later, on the frame thread, exactly once.
    virtual void fetch(const std::string& code, std::function<void(bool ok, double rate)> done) = 0;
};

class Converter
{
public:
    explicit Converter(Source& source) : source_(source) {}

    // Starts converting; on_done gets "12.34 EUR" or an error text. A code
    // asked for before answers from the cache, without asking the Source.
    void convert(int64_t cents, const std::string& code);

    bool               busy() const { return busy_; }
    const std::string& text() const { return text_; }
    int                fetches() const { return fetches_; }

    std::function<void(const std::string&)> on_done;
    ...
};

} // namespace rates
```

In the app, `Source` would be a few lines over a `.req` request. In the test
it's a fake that answers later, the way a server does, through `dil::after`:

```cpp
// tests/rates_test.cpp
class FakeSource : public rates::Source
{
public:
    std::map<std::string, double> table{ { "EUR", 0.9 }, { "JPY", 150.0 } };
    int                           delay_ms = 20;
    std::vector<std::string>      asked;

    void fetch(const std::string& code, std::function<void(bool, double)> done) override
    {
        asked.push_back(code);
        const auto it = table.find(code);
        const bool ok = it != table.end();
        const double rate = ok ? it->second : 0.0;
        dil::after(delay_ms, [done, ok, rate] { done(ok, rate); });
    }
};
```

It's the same pattern as an app's tests, which put a fake `ApiClient` in
front of the online service and a fake `sendLineWithAck` in front of the
device. A fake
written this way does more than avoid the network. It can fail on purpose,
answer slowly, and record what it was asked; the server can't do any of that
on demand.

### Waiting: `TRY_COMPARE` and `wait_until`

```cpp
DIL_TEST(Rates, converts_once_the_answer_arrives)
{
    FakeSource       source;
    rates::Converter conv(source);
    conv.convert(1000, "EUR");

    VERIFY(conv.busy());       // asked, not answered: the answer is 20 ms away
    COMPARE(conv.text(), "");
    TRY_COMPARE(conv.text(), "9.00 EUR");   // pumps dil::after until it holds (5 s cap)
    VERIFY(!conv.busy());
    COMPARE(source.asked, (std::vector<std::string>{ "EUR" }));
}

DIL_TEST(Rates, a_second_conversion_uses_the_cache)
{
    FakeSource       source;
    rates::Converter conv(source);
    conv.convert(1000, "JPY");
    VERIFY(dil::test::wait_until([&] { return !conv.busy(); }, 1000));
    conv.convert(200, "JPY");
    COMPARE(conv.text(), "300.00 JPY");   // at once: no fetch, no wait
    COMPARE(conv.fetches(), 1);
}
```

`dil/test/dil_test_loop.h` is the test's event loop. Each turn runs posted
work (`dil::post`), the frame tasks (`dil::net` completions among them) and
the `dil::after`/`dil::every` timers that are due:

| | |
| --- | --- |
| `dil::test::pump()` | one turn |
| `dil::test::wait(ms)` | turns for `ms` |
| `dil::test::wait_until(cond, ms)` | turns until `cond()` or the time is up; returns which |
| `TRY_VERIFY(cond)`, `TRY_COMPARE(a, b)` | `wait_until`, then the plain check (5 s; `_TIMEOUT` forms take ms) |

These run on **real time**. Don't use `std::this_thread::sleep_for` in a
test: nothing gets pumped while it sleeps, so the answer never comes and the
test fails late and for the wrong reason.

### Spying on a C++ signal

`dil::test::Spy` is a signal spy for C++. It works with anything that has
`id connect(callable)` and `disconnect(id)`, and records each emission's
arguments:

```cpp
DIL_TEST(Rates, on_done_fires_once_per_conversion)
{
    FakeSource       source;
    rates::Converter conv(source);
    TextSignal       done;                // connect()/disconnect() over a std::map
    conv.on_done = [&](const std::string& s) { done.emit(s); };

    dil::test::Spy<std::string> spy(done);
    conv.convert(500, "EUR");
    COMPARE(spy.count(), 0);
    VERIFY(spy.wait(1000));   // pumps until the next emission
    COMPARE(spy.count(), 1);
    COMPARE(std::get<0>(spy.at(0)), "4.50 EUR");
}
```

`count()`, `at(i)` (a `std::tuple`), `first()`, `last()`, `take_first()`,
`clear()` and `wait(ms)` are all there. Emissions from other threads are
recorded under a lock.

### The fakes DIL ships

| module | fake | how |
| --- | --- | --- |
| Bluetooth | `dil::bt::fake` (`dil/bt/dil_bt_fake.h`) | link `dil_bt.cpp` + `dil_bt_fake.cpp` instead of a real backend; a scriptable in-process `Peripheral` that advertises, accepts connections, notifies, records writes (`write_log()`), fails on demand (`fail_next_connect`, `connect_delay_ms`, `disconnect_now()`). See [BLUETOOTH.md](BLUETOOTH.md) and the reference's *A fake peripheral for tests* |
| network, as the app sees it | none needed | an interface of your own, as above; an app's `support/net_stub.cpp` also stubs `dil::net::backend` so that a request that slips through fails loudly instead of going out |
| network, `dil::net` itself | `tests/net-core/net_fake_backend.h` | a `dil::net::backend::perform()` that is not a network: `/ok`, `/slow/<ms>`, `/flaky/<n>`, `/status/<code>`, `/redirect/<n>`, `/json/<name>`, auth… The fake that `dil::net`'s and `.req`'s own suites use. You'd only need it to test a `.req` client's behaviour (retries, redirects) rather than your code above it |
| SQL | SQLite's own `:memory:` | step 4 |
| time | the screen's virtual clock | step 5 |

> **Why not a fake backend for a UI test?** A test with `DIL` files links the
> real runtime (`dil_support`), and on Windows that includes the real WinHTTP
> backend; you can't swap one backend file without rebuilding the runtime
> for that test. The interface keeps the decision in the app, where it
> belongs anyway.

---

## 4. The database

dilc checked `bills.qry` when it built it: every column, type and statement
was prepared against a real SQLite, so a misspelt column never reaches a
test. What's left to test is **behaviour**: the `require` lines, the numbers
that come back, and your layer above them. SQLite's `:memory:` database makes
that cheap. It's fresh for every test, and nothing is left on disk.

```cpp
// tests/history_test.cpp
struct Bills : dil::test::Fixture
{
    void init() override
    {
        // VERIFY stops a test function; in a fixture's init() a failure is
        // reported the same way and the test body does not run.
        VERIFY2(app::open(":memory:"), app::last_error());
    }
    void cleanup() override { app::close(); }
};

DIL_TEST_F(Bills, saving_counts_and_sums)
{
    COMPARE(app::save_bill("12.50", 2, 10), 1);
    COMPARE(app::save_bill("7", 1, 0), 2);
    COMPARE(app::bill_count(), 2);
    COMPARE(app::total_cents(), 1950);
}

DIL_TEST_F(Bills, the_qry_require_is_what_refuses_zero)
{
    // "0" parses, so this reaches bills.qry, whose `require cents > 0` says no.
    COMPARE(app::save_bill("0", 2, 10), -1);
    COMPARE(app::last_error(), "require: a bill needs an amount");
}
```

`app::open(path)` is the app's own function, the one `main.cpp` calls with
a file under `dil::platform::files_dir()`. Taking the path as an argument is
the whole trick: the test gives it `":memory:"`.

The generated classes can also be tested on their own, against a
`dil::sql::Database` the test owns:

```cpp
DIL_TEST(BillsQry, generated_statements_on_their_own)
{
    dil::sql::Database db;
    VERIFY2(db.open(":memory:"), db.error());
    const auto migrated = qry::bills::migrate(db);
    VERIFY2(migrated.success, migrated.summary());

    const auto added = qry::Bills::AddBill().set_cents(300).set_people(3).run(db);   // tip defaults to 0
    VERIFY2(added.success, added.summary());
    COMPARE(added.last_rowid, 1);

    const auto refused = qry::Bills::AddBill().set_cents(300).set_people(0).run(db);
    VERIFY(!refused.success);
    VERIFY(refused.failure == dil::sql::qry::Failure::Require);
    COMPARE(refused.message, "a bill needs someone to pay it");

    const auto missing = qry::Bills::AddBill().set_people(2).run(db);   // no cents at all
    VERIFY(missing.failure == dil::sql::qry::Failure::MissingField);

    const auto count = qry::Bills::CountBills().run(db);
    VERIFY(count.scalar.has_value());
    COMPARE(*count.scalar, 1);
}
```

`summary()` makes a good `VERIFY2` message: `ok, 1 row, rowid 7, 412 us`, or
`require: a note needs a title`. The `Failure` values are listed in
[docs/qry/08](qry/08-cpp-api.md).

**Building it.** `dil_add_queries(<target> <file.qry>)` compiles the `.qry`
into the test, the same way it does into an app:

```cmake
dil_add_test(history_test
    SOURCES  history_test.cpp "${APP}/src/app_state.cpp" "${APP}/src/split.cpp"
    INCLUDES "${APP}/src")
dil_add_queries(history_test "${APP}/bills.qry")
```

`dil_add_queries()` links `dil::sql` and SQLite, not the UI runtime, so a test
with no screen needs no `DIL`: it links against `dil_test_base`'s stand-ins
like any other C++-only test.

**Where `:memory:` doesn't reach.** Every connection to `:memory:` is a
database of its own, so anything that runs on the database **worker** (a
`.qry`'s `run_async()`, a `connection: per_thread` Database, the `Query`
element) can't see it and fails with `NotOpen`. For those, use a real file per
test under the temp directory, and delete it in `cleanup()` after
`dil::sql::qry::release_connections(path)`. The `.qry`'s own suites (`tests/qry-core/*-dtest.ps1`) cover
the async paths in depth. [docs/qry/12](qry/12-tooling-and-debugging.md)
lists them, and `dilc --dump-qry` shows what dilc made of a file.

---

## 5. The screen, driven headless

`dil::test::Screen<T>` builds one of your components and drives it the way
the phone's host does: frames on a **virtual clock**, input through the same
`dil::input` session a real touch goes through, and no window. It needs the
component compiled with `DIL_TEST_HOOKS`, which a `dil_add_test(... DIL ...)`
does for you; the hooks are the same tables the preview's inspector reads.

```cmake
dil_add_test(screen_test
    SOURCES  screen_test.cpp "${APP}/src/app_state.cpp" "${APP}/src/split.cpp"
    INCLUDES "${APP}/src"
    DIL      "${APP}/splitter.dil")
dil_add_queries(screen_test "${APP}/bills.qry")
```

### Reading, tapping, typing

```cpp
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "app_state.h"
#include "splitter.dil.h"

using dil::test::Screen;

struct SplitterScreen : dil::test::Fixture
{
    void init() override
    {
        ui::Theme::set_dark(false);
        VERIFY2(app::open(":memory:"), app::last_error());
    }
    void cleanup() override { app::close(); }
};

DIL_TEST_F(SplitterScreen, starts_asking_for_the_bill)
{
    Screen<ui::Splitter> s;
    s.settle();
    COMPARE(s->share(), "");                       // a DIL property reads as a method
    VERIFY(s.find("text:'Enter the bill'").visible());
    VERIFY(!s.find("#saveButton").enabled());      // nothing to save yet
}

DIL_TEST_F(SplitterScreen, typing_the_amount_shows_the_share)
{
    Screen<ui::Splitter> s;
    s.settle();
    s.tap("#amountField");   // focus, as a finger would
    s.type("12");            // one key event per character, as an IME sends them
    COMPARE(s->amount(), "12");
    COMPARE(s->share(), "6.60 each");
    VERIFY(s.find("text:'6.60 each'").visible());
    VERIFY(s.find("#saveButton").enabled());
}
```

A few things to note in these two tests:

- The fixture opens `:memory:` **before** the screen is made. The screen's
  `Component.onCompleted` calls `app::ensure_open()`, which keeps a database
  that's already open, so the test never touches the app's real file. A
  screen that does work on start needs that seam.
- `s->` is the generated class itself: `s->amount()` reads a property,
  `s->set_amount(v)` writes one, and both are typed.
- `s.tap("#amountField")` then `s.type(...)` is how text gets in: the field
  has to have focus, as on the phone.

### The clock

| | |
| --- | --- |
| `Screen<T> s;` / `Screen<T> s(opts);` | builds `T` and lays it out once |
| `s.frame()` / `s.frames(n)` | one / n frames of `opts.dt` (1/60 s) |
| `s.advance(ms)` | frames until the virtual clock has moved `ms` |
| `s.settle(cap = 2000)` | one frame, then frames until nothing wants another: no animation, flick, Timer or Behavior running. Fails the test at `cap` |
| `s.idle(ms)` | time passes with no frame drawn; the next frame's dt covers it |
| `s.now()` | the virtual clock, in seconds |

Animations, `Timer`s, `Behavior`s, transitions and scroll inertia all run on
this clock, so a test of a 300 ms animation takes microseconds and comes out
the same every time. **`dil::after`/`dil::every` timers that your C++ starts
do not**: they run on the real steady clock, exactly as on a device. For
those, use `dil::test::wait()`/`wait_until()` from step 3, not `advance()`.

> **Write, then frame.** A property written from the test (`s->set_amount("0")`)
> is recomputed into everything that reads it **at the next frame**. A write
> made from outside a frame asks for no frame by itself, so read what depends
> on it only after one has run: `s.frame()`, `s.advance(ms)`, or `s.settle()`
> (which always runs one frame before it looks for idle):
>
> ```cpp
> DIL_TEST_F(SplitterScreen, writing_a_property_from_the_test)
> {
>     Screen<ui::Splitter> s;
>     s->set_amount("10");     // what a binding or a handler would write
>     s->set_people(3);
>     s.frame();               // ...and the frame that recomputes what reads them
>     COMPARE(s->share(), "3.67 for 2, 3.66 for 1");
>     COMPARE(s.find("#peopleBox").prop("value"), "3");   // the two-way binding wrote the SpinBox
> }
> ```
>
> Actions (`tap`, `type`, `key`, …) run their own frames, so this only
> matters for direct writes. (Before 2026-10-19 `settle()` could return at
> once after such a write, with every binding still stale;
> `tools/docs-guides/testing/settle_probe.cpp` is the probe that showed it.)

A control that never goes idle, such as a running `BusyIndicator` or an
indeterminate `ProgressBar`, makes `settle()` spin to its cap and fail. Use
`s.frames(n)` there. It's still deterministic, because the animation runs on
the virtual clock. (One that is running where nothing of it can be seen --
scrolled out of a clipping view, on a `SwipeView` page not shown -- is idle.)

A `Screen`'s text fields copy to and paste from a clipboard of the test
process's own, not the system's: `Ctrl+C` in a test leaves what you had
copied alone, and no other program's clipboard reaches a test.
`dil::clipboard::private_text()` (`dil/runtime/dil_text_edit.h`) is what was
last copied, to check or to set before a paste.

**A host draws fewer frames than a test.** The actions above run a few frames
each, and `advance()` one every 60th of a second. A real host draws one frame
when something arrives (a touch, a key) and after that only the frames DIL
asks for: the next one, or one at a time to come (`dil::take_frame_wants()`'s
`next` and `at`). Something that needs a frame and asks for none works in such
a test and waits for the next touch on a device. To check for that, drive the
screen as a host does: one `s.frame()` per event, then after every frame

```cpp
const dil::FrameWants w = dil::take_frame_wants();
if (w.next)                    s.frame();
else if (w.at < dil::kNever) { s.idle(ms_until(w.at)); s.frame(); }
else                           /* asleep until the next event */;
```

and compare what the screen holds and shows with the same script played with a
frame every 60th of a second. `Host` in
`tests/regress/framework-1115b/framework_1115b_dtest.cpp` is that driver, with
the comparison (state and pixels) over random histories.

### Finding things: selectors

`s.find(selector)` returns a `Found` (one match or none), and
`s.find_all(selector)` returns all of them. The grammar is the same
everywhere a selector is taken: here, in a `TestCase`'s actions, and in
SignalSpy targets.

| selector | matches |
| --- | --- |
| `#saveButton` | the element with that id (a named, non-repeated one) |
| `#card/save` | `save` inside the instance `card`, and so on down |
| `Button` | an item of that type **or one built on it** (`TallButton : Button` too); your own components by name |
| `*` | any item |
| `Button{text='Save'}`, `{a='x', b=2}` | …whose properties read so (compared as text: `3`, `0.5`, `true`, `#RRGGBB`, an enum value's name) |
| `Label:nth(1)` | the second of what that part matched, in tree order |
| `A > B` / `A B` | a B that is a child / any descendant of an A |
| `text:'6.60 each'` | a Text whose visible text is exactly this |
| `role:Button`, `name:'Save'` | by `Accessible.role` / `Accessible.name` (needs `ACCESSIBILITY`) |

Everything except `#id` walks the live tree and skips what's invisible.
`dil::test::selector_ok(sel, &why)` tells you whether a selector parses.

What a `Found` gives you:

| | |
| --- | --- |
| `valid()` / `operator bool` | whether anything matched |
| `visible()`, `enabled()` | as the item is now |
| `rect()` | where it is, in **screen px** |
| `text()` | a `dil::Text`'s own text (`""` for anything else) |
| `prop("name")` | a property by name, as text: a component's declared ones, an element's own (lengths in dp) |
| `item()`, `as<T>()` | the `dil::Item*` itself |

A `Found` that matched nothing doesn't crash. Its first use fails the test
and names the selector.

> **Prefer ids and texts to positions.** `#saveButton` and `text:'Save'` keep
> working when the layout changes; `Column > Button:nth(2)` and coordinates
> don't. Give the things a test touches an `id`. It costs nothing in the app,
> since ids are compiled away.

### Acting

| | |
| --- | --- |
| `tap(sel)`, `tap(found)`, `tap(x, y)` | a finger down and up at the middle of the target, or at x, y in **dp** |
| `long_press(sel, ms = 900)`, `double_tap(sel)` | |
| `swipe(sel, dx, dy, ms = 250)`, `swipe_at(x, y, dx, dy, ms)` | a drag over ms, a move every frame; distances in dp |
| `type("text")` | one key event per character, carrying the text |
| `key(code, mods)`, `key_down`, `key_up` | `dil::keys::Key_Backspace`, `Key_Tab`, …; modifiers held |
| `back()` | the Back button through the whole back chain; returns whether something took it |
| `wheel(x, y, dx, dy)`, `mouse_drag(x0, y0, x1, y1)` | a mouse, which selects text where a finger scrolls |
| `press/move/release(id, x, y, device)`, `cancel_input()` | raw pointers, for multi-touch and gestures |

`rect()` is in screen px and `tap(x, y)` takes dp, so divide by the scale
when you aim inside a control:

```cpp
DIL_TEST_F(SplitterScreen, the_spin_box_buttons_change_people)
{
    Screen<ui::Splitter> s;
    s->set_amount("12");
    s.settle();
    // The SpinBox's + is its right end: tap 12 dp in from that edge, its middle
    // height. A rect is screen px; tap(x, y) takes dp, so divide by the scale.
    const dil::Rect r     = s.find("#peopleBox").rect();
    const float     scale = 2.625f;   // ScreenOptions' default
    s.tap((r.x + r.w) / scale - 12.0f, (r.y + r.h * 0.5f) / scale);
    COMPARE(s->people(), 3);
    COMPARE(s->share(), "4.40 each");
}

DIL_TEST_F(SplitterScreen, backspace_edits_the_amount)
{
    Screen<ui::Splitter> s;
    s.settle();
    s.tap("#amountField");
    s.type("125");
    s.key(dil::keys::Key_Backspace);
    COMPARE(s->amount(), "12");
}
```

### Signals, both ways

`s.spy("signal")` spies on the screen's own signal, and
`s.spy("#card", "picked")` on one inside it. The screen's own handlers still
run.

```cpp
DIL_TEST_F(SplitterScreen, saving_writes_the_database_and_emits)
{
    Screen<ui::Splitter> s;
    s.settle();
    auto saved = s.spy("billSaved");   // the screen's own signal
    VERIFY(saved->valid());

    s->set_amount("12.50");
    s.frame();
    s.tap("#saveButton");

    COMPARE(saved->count(), 1);
    COMPARE(saved->value(0, 0).as_int(), 1);   // emission 0, argument 0: the count
    COMPARE(app::bill_count(), 1);             // and it really is in the database
    COMPARE(app::total_cents(), 1250);
    VERIFY(s.find("text:'1 bill(s) saved'").visible());
}
```

`s.wait(*spy, ms)` runs frames until the spy hears one more emission
(`wait` on the virtual clock).

To check what your app's **C++** hears from a DIL signal, connect to it as
the app does, through the `<signal>_signal()` the generated class has:

```cpp
DIL_TEST_F(SplitterScreen, the_signal_reaches_cpp)
{
    Screen<ui::Splitter> s;
    int heard = 0;
    s->billSaved_signal().connect([&](int count) { heard = count; });
    s->set_amount("5");
    s.frame();
    s.tap("#saveButton");
    COMPARE(heard, 1);
}
```

### Calling the screen's functions

A DIL `function` becomes `fn_<name>(const dil::Ctx&, …)` on the generated
class. It needs a real frame's context, so call it through the screen:

```cpp
DIL_TEST_F(SplitterScreen, calling_the_screens_functions)
{
    Screen<ui::Splitter> s;
    s->set_amount("8");
    s.frame();
    // A function with no arguments: call() runs it inside a real frame, with
    // the Ctx a handler would get, then a few frames more.
    s.call(&ui::Splitter::fn_saveBill);
    COMPARE(s->saved(), 1);

    // One that takes arguments or answers something: call_with().
    std::string text;
    s.call_with([&](ui::Splitter& x, const dil::Ctx& c) { text = x.fn_shareText(c, "100", 4, 0); });
    COMPARE(text, "25.00 each");
}
```

`call_with` is also how a test reaches anything that has to happen "inside a
handler": the navigation tests in step 8 open routes this way.

### Other phones

`ScreenOptions` sets the size in dp, the density (`scale` = dpi / 160) and
the frame time. The defaults are 400 × 800 dp at 2.625, the test phone's
density. `start` is what the host's clock reads when the screen comes up, in
seconds (0 by default): a real host's counts from when the machine was
switched on, so `opts.start = 40.0 * 86400.0` is a phone that has been up for
forty days -- for a test of anything that keeps a time.

```cpp
DIL_TEST_F(SplitterScreen, a_wider_screen)
{
    // Field by field: the tests build as C++17, which has no designated
    // initializers -- `{ .width = 600 }` does not compile under MSVC.
    dil::test::ScreenOptions opts;
    opts.width  = 600;
    opts.height = 900;
    opts.scale  = 2.0f;
    Screen<ui::Splitter> s(opts);
    s.settle();
    const dil::Rect r = s.find("#amountField").rect();
    COMPARE_NEAR(r.w, (600.0f - 32.0f) * 2.0f, 1.0f);   // fill, less 16 dp padding each side
}
```

---

## 6. Pictures: golden screenshots

Some things only show in the pixels: a colour, a clipped corner, text that
overflows, a dark theme that forgot a surface. `s.grab()` renders the last
frame offscreen through the same renderer the phone uses, and `matches()`
compares it with a stored PNG:

```cpp
static const dil::test::MatchOptions kPictures{ 0.02, 0 };

DIL_TEST_F(SplitterScreen, picture_filled)
{
    Screen<ui::Splitter> s;
    s->set_amount("10");
    s->set_people(3);
    s->set_tip(15);
    s.settle();
    VERIFY(s.grab().matches("golden/splitter_filled.png", kPictures));
    // Just one item's rect, cropped out of the same frame.
    VERIFY(s.grab("#shareLabel").matches("golden/splitter_share.png", kPictures));
}

DIL_TEST_F(SplitterScreen, picture_dark)
{
    ui::Theme::set_dark(true);
    Screen<ui::Splitter> s;
    s->set_amount("12");
    s.settle();
    VERIFY(s.grab().matches("golden/splitter_dark.png", kPictures));
    ui::Theme::set_dark(false);   // a global: leave it as the next test expects
}
```

`grab("#shareLabel")` crops one item out of the same full-screen grab, so it
includes anything drawn over it, just as the user would see it:

![the share label, cropped](../samples/testingguide/tests/golden/splitter_share.png)

### The workflow

1. Write the test. The first run fails with *no golden there*.
2. Run it with `-update-goldens`. It writes the grab as the golden instead
   of comparing:
   ```powershell
   cd samples\testingguide\tests     # golden paths are relative to here
   ..\..\..\build\testingguide-tests\Release\screen_test.exe "SplitterScreen/picture*" -update-goldens
   ```
3. **Look at the PNG** before you commit it. The golden is now the
   definition of right.
4. Later, a mismatch writes `<name>.actual.png` and `<name>.diff.png` (red
   over a faded golden) beside the golden and logs their paths.
5. If the change was meant, run `-update-goldens` again and review the new
   PNGs in the diff like any other change.

### What every screen gets that an app gets from its host

A test process has no host, so `Screen<T>` (and a `TestCase`) sets up three
things before its first frame. You don't write any of this; it's here so a
surprising picture can be explained:

1. **A font.** The repository's Roboto Flex (Regular, Medium, Bold), which
   `dil_add_test()` embeds in the test program, installed as the default
   `sans-serif` family at 16 dp, as a phone's host does. A face from the
   repository rather than the system keeps goldens the same on every machine.
   A suite that calls `dil::font::set_default()` itself before its first
   screen keeps its own face; `dil::test::use_default_font(false)` turns the
   bundled one off.
2. **The graphics context.** Made before the first frame, quietly (a machine
   without GL hears about it at its first `grab()`). Text and images get
   their textures from the very first frame, so the first picture of a
   process has its text like every other.
3. **An empty glyph atlas.** Every screen starts from one, so where a glyph
   lands, and with it a golden's edge pixels, doesn't depend on which tests
   ran before. That is why `kPictures` above allows no pixel past the
   tolerance, and why `-shuffle` and `-repeat` give the same pictures.

`MatchOptions{ tolerance, max_px }` is the per-pixel colour distance 0..1
(0.02 by default) and how many pixels may exceed it (0 by default). Raise
`max_px` only for a golden that has to match on more than one machine or
renderer. (Before 2026-10-19 a suite had to load its own font and make the
context itself, and allow about 40 pixels for atlas order; see
`tools/docs-guides/testing/` for the probes.)

### Goldens and globals

- `Theme` is global (`ui::Theme::set_dark()`), so a test that changes it
  puts it back. The fixture's `init()` sets it as well, because a test that
  fails half way (`VERIFY` returns early) never reaches its own reset.
- Goldens are per platform and renderer: a picture from Windows' GL won't
  match one from the phone pixel for pixel. Keep a `golden/` per platform if
  you run pictures in more than one place (`dil/test`'s own rule).
  `DIL_TEST_RENDERER=d3d11` (with `-DDIL_TEST_D3D11=ON`) draws them with
  Direct3D 11 instead.
- A missing `golden/` directory is made: the first `-update-goldens` of a
  suite, and the `.actual.png` a missing golden leaves, both land.
- Keep pictures few and meaningful: a screen's main states, light and dark.
  Every golden is something a person has to re-approve when the design
  changes on purpose, so assertions should do most of the work.

---

## 7. Tests written in DIL: `TestCase`

The same screen can be tested from DIL. This is a `TestCase`:
a component that holds what it tests as ordinary children, reads and writes
their properties by name, and acts through the same selector engine.

```dil
// tests/splitter.test.dil
import "../splitter.dil"

native {
#include "app_state.h"
}

SplitterTest : TestCase {
    id: tc

    function resetDatabase() native {
        app::open(":memory:");
    }

    Splitter { id: sp; width: 400; height: 800 }

    SignalSpy { id: saved; target: sp; signalName: "billSaved" }

    // One instance serves every test, so init() puts
    // back what a test may have changed.
    function init() {
        tc.resetDatabase()
        sp.amount = ""
        sp.people = 2
        sp.tip = 10
        sp.saved = 0
        sp.status = ""
        saved.clear()
        wait(0)
    }

    function test_share_follows_the_inputs() {
        sp.amount = "12"
        wait(0)
        compare(sp.share, "6.60 each")
        sp.people = 3
        wait(0)
        compare(sp.share, "4.40 each")
    }
    ...
}
```

```cmake
dil_add_test(splitter_dil_test
    SOURCES  "${APP}/src/app_state.cpp" "${APP}/src/split.cpp"
    INCLUDES "${APP}/src"
    DIL      "${APP}/splitter.dil" "${CMAKE_CURRENT_LIST_DIR}/splitter.test.dil")
dil_add_queries(splitter_dil_test "${APP}/bills.qry")
```

There's no C++ test file. dilc writes the registration, and the `SOURCES`
are only the app code the screen calls into.

### How a TestCase runs

- **One instance for the whole file.** `initTestCase()` runs once, then
  `init()` / `test_*` / `cleanup()` for each test, then `cleanupTestCase()`.
  State carries over from one test to the next unless `init()` resets it,
  as above.
- **A write needs a frame**, the same rule as step 5: `wait(0)` after
  writing a property, before reading what depends on it. Actions (`tap`,
  `type`, …) run their own frames.
- A `native` function in the TestCase reaches the app's C++, here to give
  each test a fresh database.

### Rows

`rows` is `_data()` done declaratively: each row's fields become the test
function's arguments.

```dil
    rows test_tip {
        row "none"    { tip: 0;  want: "6.00 each" }
        row "ten"     { tip: 10; want: "6.60 each" }
        row "fifteen" { tip: 15; want: "6.90 each" }
        row "uneven"  { tip: 5;  want: "6.30 each" }
    }
    function test_tip(tip: int, want: string) {
        sp.amount = "12"
        sp.tip = tip
        wait(0)
        compare(sp.share, want)
    }
```

### Acting on elements

An action takes a selector string **or an element**. dilc turns `sp.saveButton`
into the selector of its id path, `#sp/saveButton`:

```dil
    function test_typing() {
        tap(sp.amountField)
        type("9.99")
        compare(sp.amount, "9.99")
        compare(sp.share, "5.50 for 1, 5.49 for 1")   // 9.99 + 1.00 tip, between two
    }

    function test_save_emits_with_the_count() {
        sp.amount = "20"
        wait(0)
        tap("#sp/saveButton")
        compare(saved.count, 1)
        compare(saved.signalArguments[0][0], 1)
        compare(sp.saved, 1)
        tap(sp.saveButton)
        compare(saved.count, 2)
        compare(sp.saved, 2)
    }

    function test_nothing_to_save() {
        compare(sp.share, "")      // so Save is disabled
        tap(sp.saveButton)
        compare(saved.count, 0)
        verify(!saved.wait(100))   // virtual time: returns at once, false
    }

    function test_a_selector_by_type_and_text() {
        sp.amount = "12"
        wait(0)
        tap(`Button{text='Save'}`)
        compare(saved.count, 1)
    }
```

> **An inner id is a target, and its properties can be read.** `tap(sp.saveButton)`
> and `SignalSpy { target: sp.saveButton }` work, and in a test function
> (since 2026-10-19) so does reading through it: `verify(sp.saveButton.enabled)`,
> `compare(sp.saveButton.text, dTr("Save"))`. What can be read is what the inner
> element's component declares (`text`, `checked`, ...) plus `enabled`, `visible`
> and `opacity` -- the element's own flags, not the inherited "effective"
> `enabled`. A binding cannot read inside an instance ("a binding cannot read
> inside an instance"), and neither can a test reach an element inside a
> repeated block this way (use a selector, as in `"Label:nth(2)"`). Reading what
> the component *exposes* (`sp.share` here) is still the sturdier test: it does
> not break when the screen is rearranged.

A selector with `{ }` is written as a template literal (backquotes), because
`{ }` in a string literal is interpolation.

### What a TestCase has

| | |
| --- | --- |
| checks | `verify(c)`, `compare(a, b)`, `fuzzyCompare(a, b, delta)`, `tryVerify(c [, ms])`, `tryCompare(a, b [, ms])`, `skip("why")`, `fail("msg")`, `ignoreWarning("text")` |
| time | `wait(ms)`: frames on the virtual clock |
| actions | `tap`, `swipe`, `keyClick`, `type`, `back`, by selector or element |
| Test action names | `mouseClick`, `mousePress`, `mouseRelease`, `mouseMove`, `mouseDoubleClickSequence`, `mouseWheel`, `keyClick`, `keyPress`, `keyRelease`, `keySequence("Ctrl+A")`, `touchEvent(item).press(…).move(…).release(…).commit()` |
| `SignalSpy` | `count`, `valid`, `signalName`, `signalArguments[i][j]`, `clear()`, `wait(ms)` |
| benchmarks | a `benchmark_*` function, or a `benchmark { }` block |

Two differences from other frameworks:

- **`tryCompare(a, b, ms)` takes two values**, not
  `tryCompare(obj, "prop", value)`. While it waits it runs the TestCase's
  frames, as events are processed: an animation, a `Timer` or a binding moves
  on the virtual clock, and a thread's answer is pumped in real time. It gives
  up once both clocks have passed `ms` (5000 by default). `tryVerify` is the
  same for a condition.
- A TestCase always runs at the default 400 × 800 dp, scale 2.625. For
  another size, test from C++ with `ScreenOptions` (step 5).

`dil/test/proof/g1/spy.test.dil` uses every one of these and is a good
second example.

### C++ or DIL?

Both drive the same engine, so pick whichever reads better for the test.

| from C++ (`Screen<T>`) | in DIL (`TestCase`) |
| --- | --- |
| reaching C++ state (`app::bill_count()`) is direct | a `native` function is needed for that |
| fixtures, rows, picture checks, another screen size | rows, `SignalSpy`, test action names |
| each test gets a fresh screen | one instance; `init()` resets |
| the screen's inner ids by selector only | `tap(sp.saveButton)`, `sp.saveButton.enabled` read naturally |

---

## 8. Routes, requests and other declared files

DIL's declared files (`.qry`, `.req`, `.nav`) are checked by dilc at build
time. That doesn't make their behaviour correct, though, so here's how each
one is tested.

**`.qry`**: step 4.

**`.nav` (routes).** Give `dil_add_test` the routes and link prefixes the app
declares, and open routes from inside a frame, as a handler does:

```cmake
dil_add_test(navtest
    SOURCES navtest_test.cpp
    DIL     pages.dil shell.dil
    ROUTES  routes.nav
    LINKS   "myapp:" "https://example.com/app")
```

```cpp
// A route called from a handler: inside a frame, so it is served at once.
template <class S, class F>
void in_handler(S& s, F f)
{
    s.call_with([&](auto&, const dil::Ctx&) { f(); });
}

DIL_TEST(Nav, opens_a_held_page_with_its_argument)
{
    Screen<ui::Shell> s;
    in_handler(s, [] { ui::Nav::fn_book(42); });
    s.advance(700);                       // past the slide
    VERIFY(ui::Nav::current() == ui::NavRoute::book);
    COMPARE(ui::Nav::depth(), 1);
    VERIFY(s.find("text:'book 42'").visible());
}
```

`tests/controls-nav/navtest/navtest_test.cpp` covers the whole of it: Back, two
stacks, `Nav.open(url)`, links, and the back stack persisted and replayed.

**`.req` (requests).** Test your code against the interface you put in front
of the request (step 3). A `.req`'s own behaviour (mapping, retries,
redirects, auth) is what `tests/net-req/req-*-dtest.ps1` test against the
fake backend. A `.req` that fails to compile shows up in the build, and
`tests/net-req/req-error-test.ps1` is the pattern for testing what dilc
**refuses**: a list of bad files and the message each one must get.

**Whether a `.dil` compiles at all** is the build's job. Compiler-diagnostic
suites (the `cases.ps1` scripts under `tools/dil-v*`) are how DIL itself
tests dilc. An app doesn't need them.

---

## 9. Scripting the desktop preview

The preview (`tools\preview.ps1`) runs the app's own screens on Windows with
the device's metrics. Every command-line option is meant for scripting: put
the screen in a state, act on it, take a screenshot, and exit, all without
anyone touching it. It's not a test runner (nothing passes or fails), but
it's the quickest way to *see* a state, and to check one by measuring
pixels.

```powershell
.\build.ps1 samples\testingguide          # once: configures build\arm64-v8a-testingguide
.\tools\preview.ps1 -Project samples\testingguide  # builds the preview target and runs it
```

| option | does |
| --- | --- |
| `--set prop=value` | writes a property of the screen through reflection, as the panel does (repeat it) |
| `--set-delay s` | …after this long |
| `--tap x,y` | a touch at device px (quote it in PowerShell: `'372,429'`) |
| `--swipe x0,y0,x1,y1[,ms]` | a straight drag, a move per frame |
| `--wait ms` | rest between two gestures |
| `--key K` | a key: a character or a `Key_` name without the prefix, `Ctrl+`/`Shift+`/… in front |
| `--hover x,y`, `--wheel x,y,n` | a mouse |
| `--frame-time 16ms` | every frame claims exactly this, so animations land at the same moment each run |
| `--frames n` / `--shot-frames n` | how many frames before the shot |
| `--shot file.bmp` | writes the device's screen and exits |
| `--shot-delay s` | waits s seconds instead (to let a hot reload land) |
| `--dump-inspect file` | writes the inspector's tables: slots, every frame that did work, frame counts |
| `--device n`, `--zoom z`, `--list`, a component name | which phone, how big, which screen |

The Splitter in a filled-in state, shot without a click (left), and a tap
on **Save** with the clock pinned, so the result is the same every run
(right):

```powershell
.\tools\preview.ps1 -Project samples\testingguide -NoBuild --zoom 0.5 --set amount=10 --set people=3 --set tip=15 --frames 30 --shot filled.bmp
.\tools\preview.ps1 -Project samples\testingguide -NoBuild --zoom 0.5 --frame-time 16ms --set amount=10 --tap '609,1062' --frames 30 --shot saved.bmp
```

| `--set` × 3 | `--set amount=10 --tap` on Save |
| --- | --- |
| ![preview, filled in](images/testing/preview_filled.png) | ![preview, after Save](images/testing/preview_saved.png) |

`--tap` takes **device** px, not the shot's: the preview prints the zoom it
actually used (`zoom 0.371` here, because 0.5 didn't fit the window; it says so
as it starts, "zoom 0.500 does not fit the 1920x1030 work area", and again when it
lowers it for the shot, and the title bar reads "(asked 0.50, did not fit)"), so a
point at (226, 394) in the shot is (226 / 0.371, 394 / 0.371) ≈ (609, 1062)
on the device. The same app logic runs as on the phone, so this tap
really wrote a row to the preview's database (under `%TEMP%`, where
`app::dir` points on the desktop), and it reads "1 bill(s) saved".
`tools/docs-guides/testing/bmp_to_png.py` turns a shot into a PNG.

Keys and swipes go the same way:

```powershell
.\tools\preview.ps1 -NoBuild --set page=3 --key Tab --key Right --key Space --frames 80 --shot keys.bmp
.\tools\preview.ps1 -NoBuild --set page=3 --swipe '586,1698,586,1347,400' --frames 140 --shot inner.bmp
```

### Measuring a shot

`tools/probe-screenshot.ps1` finds a solid colour's bounding box in a shot
and reports it in px and in dp. That's how to check "the button is 48 dp
tall" against what's actually drawn, in the preview or on the phone:

```powershell
.\tools\preview.ps1 -NoBuild --zoom 0.5 --shot shot.bmp
.\tools\probe-screenshot.ps1 -Png shot.bmp -Hex 6750a4 -Scale 1.40625 -Tolerance 1
```

`-Scale` is device px per dp: `dpi / 160 × zoom` (2.8125 × 0.5 for the
moto g86 at half size). `-Region x0,y0,x1,y1` narrows the search when a
colour is used in more than one place.

### What a frame costs

`--dump-inspect` writes the slot table, each frame that did work with the
slots it evaluated, and one character per frame (`.` not needed, `d` needed
by a deadline or input, `n` asking for the next). For the tap above (`--dump-inspect inspect.txt` added to that command line):

```text
component Splitter
elements 16
slots 38

# slot table: index, level, element, geometry, name
slot   2  level 0  -                      amount
slot   7  level 0  -                      share
...
frame   0.056s  layout 6  flush 2  measure 23752  arrange 18516  ...  [scale, bounds, amount, ...]
...
need dnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnnn
```

Take it before and after a change and diff the two. A screen left alone should show only `.`s; an `n`
streak means something keeps asking for frames and burns battery.
[docs/debugging/DEBUGGING_A_LAYOUT_BUG.md](debugging/DEBUGGING_A_LAYOUT_BUG.md)
walks through using it.

---

## 10. Running everything

`tests/dil-test.ps1` finds every `CMakeLists.txt` in the repository that
calls `dil_add_test()`, so `samples/testingguide/tests` is included without
being listed. It builds dilc once, builds and runs each suite in its own
`build\dt-<name>` directory, side by side, and prints one table.

```powershell
.\tests\dil-test.ps1                            # everything (well over 10 minutes)
.\tests\dil-test.ps1 -Suites samples\testingguide\tests     # one suite, by directory
.\tests\dil-test.ps1 -Filter testingguide       # the suites whose directory contains "testingguide"
.\tests\dil-test.ps1 -Suites samples\testingguide\tests -Test screen   # ...only its ctest names matching "screen"
.\tests\dil-test.ps1 -Suites samples\testingguide\tests,dil\test\proof\t4
.\tests\dil-test.ps1 -Jobs 4 -Verbose           # 4 at a time; re-run failures alone
```

- `-Filter x` picks the suites whose directory contains `x`; `-Test x` is
  passed to ctest as `-R x` inside each suite and picks its tests. A suite
  in which nothing ran -- a `-Test` that matches none of its tests -- is
  reported as failed ("no tests ran"), not as a pass.
- `-Jobs n` caps how many suites run at once. The default is one per 4 GB of
  RAM, because each suite's own build already uses every core.
- Each suite's output goes to `build\dt-logs\<suite>.log`. The console gets
  one line per suite, plus the end of the log when a suite fails.
- `-Verbose` re-runs each failed suite **alone**. If it passes alone but
  failed beside the others, the suites clash (a fixed port, a shared file);
  it's not a bug in the code under test.
- `-Device` also runs the plain-executable suites on the phone (step 11).

Inside one CMake build, `ctest -L dil` runs every `dil_add_test` target, and
`ctest -R screen` runs one.

Two runner options to use regularly:

- **`-shuffle -repeat 3`** catches tests that depend on each other: global
  state left behind, an order-dependent picture. This guide's step 6 traps
  were found exactly this way. The seed is printed, and `-seed n` replays an
  order.
- **`-layout-check`** (or `DIL_LAYOUT_CHECK=1` in the environment) lays out
  the whole tree again after each incremental layout pass and fails the test
  on any item the two place differently. Turn it on for UI suites now and
  then.

---

## 11. On the phone

The desktop runs the same generated C++ and the same runtime, but the
phone's compiler, libc, GPU and platform glue are different. A suite that
passes on both is worth more than one that passes twice on the desktop.

**A suite with no JNI and no `grab()`** (the core, JSON, SQL, a `Screen<T>`
without pictures) is an ordinary executable:

```powershell
.\tests\dil-test-device.ps1 -Project samples\testingguide\tests -Target split_test,history_test
.\tests\dil-test-device.ps1 -Project samples\testingguide\tests -Target split_test -TestArgs '-v2'
```

It cross-builds for arm64, pushes to `/data/local/tmp` and runs over `adb
shell`, with no install, so the install problems some phones have don't
apply.

**A suite that needs JNI or a GL surface** (`dil::bt`, Android's network
backend, the IME, `FileProvider`, `grab()`) needs an activity.
`dil_android_test_apk(<name> SOURCES … DIL …)` builds one laid out like any
app, so the usual script packages it:

```powershell
.\build.ps1 -Project path\to\that\test -Install
```

Supply the test's own `AndroidManifest.xml`; only the test knows which
permissions it needs. `dil/test/android/AndroidManifest.example.xml` is a
starting point.

Pictures taken on the phone get goldens of their own (step 6). And what a
headless test can't feel (a real finger, the keyboard, scrolling inertia,
TalkBack) still needs a person with the phone. Keep a short written checklist
for that and run it before a release.

---

## 12. CI

What a CI job runs is what you run locally, minus the window:

```powershell
# configure + build + run, results as JUnit for the CI's test tab
cmake -S samples/testingguide/tests -B build/ci-tests -A x64
cmake --build build/ci-tests --config Release
Push-Location samples/testingguide/tests
foreach ($t in 'split_test','rates_test','history_test','screen_test','splitter_dil_test') {
    & ..\..\..\build\ci-tests\Release\$t.exe -silent -o "..\..\..\build\ci-tests\$t.xml,junit" -o "-,txt"
    if ($LASTEXITCODE) { $failed = $true }
}
Pop-Location
if ($failed) { exit 1 }
```

or simply `ctest --test-dir build/ci-tests -C Release -L dil --output-on-failure`.

- **The exit code is the verdict**: each executable returns how many tests
  failed.
- **Keep the pictures' leftovers.** Upload `golden/*.actual.png` and
  `*.diff.png` as job artifacts; they're how a reviewer sees what changed.
- **Never run `-update-goldens` in CI.** Goldens are changed by a person and
  reviewed in the pull request.
- Run the picture suites on the platform their goldens come from (Windows
  GL here). A Linux runner needs goldens of its own.
- A nightly `-shuffle -repeat 3 -layout-check` costs little and finds the
  order-dependent failures before they turn into flaky builds.
- The phone (`dil-test-device.ps1`) needs a device attached to the runner;
  most teams run it on a machine with one plugged in, not in hosted CI.

---

## 13. When a test fails

**Read the message first.** A `COMPARE` prints both values and where; a
failure inside an EXPECT block lists every value that was off; a picture
names its `.actual.png` and `.diff.png`; a `Found` that matched nothing
names the selector.

**Run it alone, from its directory:**

```powershell
cd samples\testingguide\tests
..\..\..\build\testingguide-tests\Release\screen_test.exe "SplitterScreen/a_refused*" -v2
```

`-v2` prints every check, passing ones included, so you can see the last
thing that went right. Run from the tests' directory: golden paths, and any
other relative path, resolve from there, as they do under ctest.

**Under a debugger**, set the working directory to the tests' directory as
well. In Visual Studio that's the target's *Debugging → Working Directory*.
Add the filter as the command argument to stop on just one test.

**Common causes, and what they look like**

| symptom | usually |
| --- | --- |
| a binding still has its old value after `s->set_x(...)` | no frame since the write: `s.frame()` or `s.settle()` (step 5) |
| a TestCase reads an old value after a write | `wait(0)` after writing |
| passes alone, fails in the suite, or under `-shuffle` | global state: `Theme`, statics, a database or file left open, a picture's first-grab context (step 6) |
| `settle(): still wanting a frame after 2000 of them` | something animates forever (a BusyIndicator, a Timer with `repeat`); use `frames(n)` or stop it |
| a picture has no text | the suite turned the bundled font off (`use_default_font(false)`), or its own `set_default()` face failed to load (step 6) |
| a picture differs by a few edge pixels on another machine or renderer | GPU antialiasing; give `MatchOptions` a small `max_px`, or keep goldens per platform |
| a `dil::after` callback never runs | the test advanced the virtual clock (`advance`) where it needed real time (`wait`, `TRY_COMPARE`) |
| `no signal "x"` | the signal name, or the id path, is wrong: `s.spy("#card", "picked")` |
| `a TestCase reads an inner element's declared properties, enabled, visible and opacity` | reading something else through an inner id, `sp.okButton.width` (step 7) |
| a TestCase fails only after another test | the one instance kept state: reset it in `init()` |
| `ctest` fails, running by hand passes | the working directory: ctest uses the tests' source directory |
| a warning makes the suite fail | `DIL_FAIL_ON_WARNING(Suite)` is on for it, or an `EXPECT_LOG` wasn't met |
| link errors naming `kGiven_Accessible_…` | the controls and the app were generated with different `--accessibility` settings; an ad-hoc runner must pass the same flags to both (the CMake build does) |

**Log lines.** What the code under test logs (`dil::log`) is printed with
the test it happened in, so read the lines above the `FAIL!`.
`EXPECT_LOG(Warning, "regex")` (`ignoreWarning` in a TestCase) states that a
log line is expected and swallows it. `DIL_FAIL_ON_WARNING(Suite)` makes any
unexpected warning a failure, which suits a suite that should be quiet.

**Layout.** If an item's place is wrong in a test, run with
`-layout-check`. When the incremental layout and a full one disagree, that
names the item. Then see
[docs/debugging/DEBUGGING_A_LAYOUT_BUG.md](debugging/DEBUGGING_A_LAYOUT_BUG.md).

---

## Cheat sheet

```cpp
#include "dil/test/dil_test.h"          // DIL_TEST, checks, rows, fixtures, benchmarks
#include "dil/test/dil_test_loop.h"     // pump, wait, wait_until (real time)
#include "dil/test/dil_test_spy.h"      // Spy<Args...> for C++ signals
#include "dil/test/dil_test_screen.h"   // Screen<T>, selectors, grab()

DIL_TEST(Suite, name) { VERIFY(c); COMPARE(a, b); EXPECT_COMPARE(a, b); }
DIL_TEST_ROWS(Suite, name, Row, { "tag", ... }, ...) { use(row); }
struct F : dil::test::Fixture { void init() override; void cleanup() override; static void initSuite(); };
DIL_TEST_F(F, name) { ... }
DIL_BENCH(Suite, name) { DIL_BENCH_LOOP { work(); } }
TRY_COMPARE(conv.text(), "9.00 EUR");                 // waits, real time

dil::test::Screen<ui::X> s;               // or s(opts): width, height (dp), scale, dt
s.settle(); s.frame(); s.advance(300);    // virtual clock; settle() runs a frame first
s->prop(); s->set_prop(v);                // the generated class
s.tap("#id"); s.type("12"); s.key(dil::keys::Key_Tab); s.swipe("#list", 0, -300); s.back();
s.find("text:'Save'").visible();  s.find("#box").prop("value");  s.find_all("Label").size();
auto spy = s.spy("signal"); spy->count(); spy->value(0, 0).as_int(); s.wait(*spy, 500);
s.call(&ui::X::fn_save);  s.call_with([](ui::X& x, const dil::Ctx& c) { x.fn_f(c, 1); });
VERIFY(s.grab().matches("golden/x.png", dil::test::MatchOptions{ 0.02, 0 }));   // -update-goldens to (re)write
```

```dil
XTest : TestCase {
    X { id: x }
    SignalSpy { id: spy; target: x; signalName: "done" }
    function init() { x.value = 0; spy.clear(); wait(0) }
    function test_tap() { tap(x.button); compare(spy.count, 1) }
    rows test_add { row "one" { a: 1; want: 2 } }
    function test_add(a: int, want: int) { x.value = a + 1; wait(0); compare(x.value, want) }
}
```

```cmake
include(path/to/dil/CMakeLists.txt)
dil_add_test(logic_test SOURCES logic_test.cpp ../src/logic.cpp INCLUDES ../src)
dil_add_test(screen_test SOURCES screen_test.cpp ../src/logic.cpp DIL ../ui/x.dil)
dil_add_queries(screen_test ../app.qry)         # a .qry, as in the app
dil_add_test(x_dil_test DIL ../ui/x.dil x.test.dil)
```

```powershell
.\tests\dil-test.ps1 -Suites myapp\tests                   # build + run, one table
exe "Suite/*" -v2 | -functions | -shuffle -repeat 3 | -update-goldens | -layout-check | -o r.xml,junit
.\tests\dil-test-device.ps1 -Project tests -Target logic_test   # on the phone, no install
.\tools\preview.ps1 -NoBuild --set p=1 --tap '100,200' --frame-time 16ms --frames 60 --shot s.bmp
```
