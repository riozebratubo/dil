// DIL Test's own suite, the passing half: every check, in every form, passing;
// rows, fixtures, suite hooks, benchmarks, Spy, the loop, the log checks and
// show()/equal(). It must exit 0. selftest_fail.cpp is the other half.

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_spy.h"

#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"

#include <atomic>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

namespace {

// A signal of the shape Spy takes: connect() gives an id, disconnect(id).
template <typename... A>
struct Signal
{
    std::map<int, std::function<void(A...)>> slots;
    int                                       next = 0;
    int connect(std::function<void(A...)> f)
    {
        slots[++next] = std::move(f);
        return next;
    }
    void disconnect(int id) { slots.erase(id); }
    void operator()(A... a)
    {
        for (auto& [id, f] : slots)
            f(a...);
    }
};

struct Point
{
    int x, y;
    bool operator==(const Point& o) const { return x == o.x && y == o.y; }
};
std::string dil_show(const Point& p) { return "Point(" + std::to_string(p.x) + ", " + std::to_string(p.y) + ")"; }

struct RectLike
{
    float x, y, w, h;
};

struct ColorLike
{
    uint32_t        v;
    static ColorLike rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        return { (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)g << 8 | r };
    }
    uint32_t u32() const { return v; }
};

struct Dumps
{
    std::string dump() const { return "{\"a\":1}"; }
};

enum class Mode
{
    A = 3,
};

} // namespace

namespace dil::test {
template <typename... A>
Spy(::Signal<A...>&) -> Spy<A...>;
}

//-----------------------------------------------------------------------------

DIL_TEST(Checks, verify_forms)
{
    VERIFY(1 + 1 == 2);
    VERIFY2(true, "never shown");
    VERIFY2(true, std::string("never shown either"));
    EXPECT(true);
    EXPECT2(true, "no");
    DIL_VERIFY(true);
    VERIFY(!dil::test::failed());
}

DIL_TEST(Checks, compare_forms)
{
    COMPARE(2 + 2, 4);
    COMPARE(std::string("a"), "a");
    COMPARE("a", std::string("a"));
    COMPARE((const char*)"abc", (const char*)"abc");   // by content, not address
    COMPARE(std::string_view("x"), "x");
    COMPARE(3u, 3);
    COMPARE(-1LL, -1);
    COMPARE(0.1 + 0.2, 0.3);                           // fuzzy
    COMPARE(1.0f / 3.0f, 0.3333333f);
    COMPARE(0.0, 1e-13);                               // zero within 1e-12
    COMPARE(std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN());
    COMPARE((std::vector<int>{ 1, 2 }), (std::vector<int>{ 1, 2 }));
    COMPARE((std::vector<double>{ 0.1 + 0.2 }), (std::vector<double>{ 0.3 }));
    COMPARE((std::vector<std::string>{ "a" }), (std::vector<const char*>{ "a" }));
    COMPARE((Point{ 1, 2 }), (Point{ 1, 2 }));
    COMPARE(Mode::A, Mode::A);
    COMPARE_NEAR(1.0, 1.05, 0.1);
    COMPARE_LT(1, 2);
    COMPARE_LE(2, 2);
    COMPARE_GT(3, 2);
    COMPARE_GE(3, 3);
    COMPARE_NE(1, 2);
    COMPARE_NE(std::string("a"), "b");
    EXPECT_COMPARE(1, 1);
    EXPECT_NEAR(1.0, 1.0, 0.0);
    EXPECT_LT(1, 2);
    EXPECT_LE(1, 1);
    EXPECT_GT(2, 1);
    EXPECT_GE(1, 1);
    EXPECT_NE(1, 2);
}

DIL_TEST(Checks, skip_after_passing_checks)
{
    VERIFY(true);
    SKIP("skipping is not failing");
}

DIL_TEST(Checks, expect_fail_then_xfail)
{
    EXPECT_FAIL("", "a known bug, reported as XFAIL");
    COMPARE(1, 2);
    COMPARE(1, 1);   // the expectation was used up; this one is ordinary
}

//-----------------------------------------------------------------------------

namespace {
struct NumberRow
{
    const char* tag;
    int         in;
    int         want;
};
} // namespace

DIL_TEST_ROWS(Rows, doubles, NumberRow, { "zero", 0, 0 }, { "one", 1, 2 }, { "neg", -2, -4 })
{
    COMPARE(row.in * 2, row.want);
}

namespace {
struct TextRow
{
    std::string tag;
    std::string in;
};
} // namespace

DIL_TEST_ROWS(Rows, string_tags, TextRow, { "a b", "x" }, { "c", "y" })
{
    COMPARE(row.in.size(), 1u);
}

DIL_TEST(Rows, expect_fail_in_one_row_only)
{
    for (int i = 0; i < 2; ++i)
    {
        dil::test::set_row(i ? "second" : "first");
        EXPECT_FAIL("second", "only the second row is expected to fail");
        COMPARE(i, 0);
    }
}

//-----------------------------------------------------------------------------

namespace {
bool g_fixture_suite_up = false;
int  g_fixture_inits = 0;
int g_fixture_cleanups = 0;

struct Counted : dil::test::Fixture
{
    int value = 0;
    void init() override
    {
        ++g_fixture_inits;
        value = 42;
    }
    void cleanup() override { ++g_fixture_cleanups; }
    static void initSuite() { g_fixture_suite_up = true; }
    static void cleanupSuite() { g_fixture_suite_up = false; }
};
} // namespace

DIL_TEST_F(Counted, init_ran)
{
    COMPARE(value, 42);
    VERIFY(g_fixture_suite_up);
    COMPARE(g_fixture_inits, g_fixture_cleanups + 1);
    value = 7;
}

DIL_TEST_F(Counted, fresh_fixture_each_test)
{
    COMPARE(value, 42);
    VERIFY(g_fixture_suite_up);
}

//-----------------------------------------------------------------------------

namespace {
int g_hook_init = 0;
void hooks_init() { ++g_hook_init; }
} // namespace

DIL_TEST_SUITE_HOOKS(Hooks, nullptr, nullptr, &hooks_init, nullptr);

DIL_TEST(Hooks, init_before_each)
{
    VERIFY(g_hook_init >= 1);
}

//-----------------------------------------------------------------------------

DIL_TEST(Show, values)
{
    using dil::test::show;
    COMPARE(show(1), "1");
    COMPARE(show(-7LL), "-7");
    COMPARE(show(true), "true");
    COMPARE(show('x'), "'x'");
    COMPARE(show('\n'), "'\\n'");
    COMPARE(show(0.1), "0.1");
    COMPARE(show(1.0 / 3.0), "0.3333333333333333");
    COMPARE(show(0.5f), "0.5");
    COMPARE(show(std::string("a\"b")), "\"a\\\"b\"");
    COMPARE(show("tab\there"), "\"tab\\there\"");
    COMPARE(show((const char*)nullptr), "nullptr");
    COMPARE(show(nullptr), "nullptr");
    COMPARE(show(std::vector<int>{ 1, 2, 3 }), "[1, 2, 3]");
    COMPARE(show(std::optional<int>()), "nullopt");
    COMPARE(show(std::optional<int>(5)), "5");
    COMPARE(show(std::make_pair(1, std::string("a"))), "(1, \"a\")");
    COMPARE(show(std::make_tuple(1, 2.5, false)), "(1, 2.5, false)");
    COMPARE(show(Point{ 3, 4 }), "Point(3, 4)");
    COMPARE(show(Mode::A), "3");
    COMPARE(show(RectLike{ 1, 2, 30, 40 }), "Rect(1, 2 30x40)");
    COMPARE(show(ColorLike::rgba(0x11, 0x22, 0x33, 0xFF)), "#FF112233");
    COMPARE(show(Dumps{}), "{\"a\":1}");
    COMPARE(show(std::numeric_limits<double>::infinity()), "inf");
    COMPARE(show(std::string("\xC3\xA9")), "\"\xC3\xA9\"");   // UTF-8 passes through
}

DIL_TEST(Show, fuzzy_equal)
{
    VERIFY(dil::test::fuzzy_equal(1.0, 1.0 + 1e-14));
    VERIFY(!dil::test::fuzzy_equal(1.0, 1.0 + 1e-9));
    VERIFY(dil::test::fuzzy_equal(0.0, -0.0));
    VERIFY(!dil::test::fuzzy_equal(0.0, 1e-9));
    VERIFY(!dil::test::fuzzy_equal(std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()));
    VERIFY(dil::test::fuzzy_equal(1.0f, 1.000001f));
    VERIFY(!dil::test::fuzzy_equal(1.0f, 1.001f));
    VERIFY(!dil::test::equal(-1, 4294967295u));   // no sign trouble
    VERIFY(dil::test::equal(4294967295u, 4294967295LL));
}

//-----------------------------------------------------------------------------

DIL_TEST(Spy, records_and_disconnects)
{
    Signal<int, const std::string&> sig;
    {
        dil::test::Spy spy(sig);
        sig(1, "one");
        sig(2, "two");
        COMPARE(spy.count(), 2);
        COMPARE(std::get<0>(spy.at(0)), 1);
        COMPARE(std::get<1>(spy.last()), "two");
        auto first = spy.take_first();
        COMPARE(std::get<1>(first), "one");
        COMPARE(spy.count(), 1);
        spy.clear();
        VERIFY(spy.empty());
    }
    VERIFY(sig.slots.empty());
}

DIL_TEST(Spy, waits_for_a_thread)
{
    Signal<int>          sig;
    dil::test::Spy<int>  spy(sig);
    std::thread          t([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        sig(9);
    });
    // Pumped until the thread's one emission is in, however late or early it
    // lands: spy.wait() waits for one after the call, and on a loaded machine
    // (the full suite) the thread could already have fired before it was
    // made, leaving it waiting for a second that never comes. Joined before
    // anything can return, or the thread's destructor aborts the run.
    const bool got = dil::test::wait_until([&] { return spy.count() >= 1; }, 5000);
    t.join();
    VERIFY(got);
    COMPARE(spy.count(), 1);
    COMPARE(std::get<0>(spy.first()), 9);
}

//-----------------------------------------------------------------------------

DIL_TEST(Loop, runs_after_and_post)
{
    int fired = 0;
    dil::after(10, [&] { ++fired; });
    dil::post([&] { fired += 10; });
    TRY_COMPARE(fired, 11);
    TRY_VERIFY_TIMEOUT(fired == 11, 100);
    dil::test::wait(5);
    COMPARE(fired, 11);
}

DIL_TEST(Loop, wait_until_times_out)
{
    const auto t0 = std::chrono::steady_clock::now();
    VERIFY(!dil::test::wait_until([] { return false; }, 30));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    COMPARE_GE(ms, 30.0);
}

//-----------------------------------------------------------------------------

DIL_TEST(Log, expect_log_swallows_the_line)
{
    EXPECT_LOG(Warning, "disk [0-9]+ is full");
    EXPECT_LOG_TEXT(Error, "exact text, (with) regex characters.*");
    dil::log_warning("app", "disk %d is full", 3);
    dil::log_error("app", "exact text, (with) regex characters.*");
}

DIL_TEST(Log, from_another_thread)
{
    EXPECT_LOG(Info, "^from a worker$");
    std::thread([] { dil::log_info("worker", "from a worker"); }).join();
}

DIL_FAIL_ON_WARNING(StrictLog);

DIL_TEST(StrictLog, expected_warning_does_not_fail)
{
    EXPECT_LOG(Warning, "allowed");
    dil::log_warning("app", "this one is allowed");
    dil::log_info("app", "info lines never fail a strict suite");
}

//-----------------------------------------------------------------------------

DIL_BENCH(Bench, string_append)
{
    std::string s;
    DIL_BENCH_LOOP
    {
        s += 'x';
        if (s.size() > 1000)
            s.clear();
    }
    VERIFY(s.size() <= 1000);
}
