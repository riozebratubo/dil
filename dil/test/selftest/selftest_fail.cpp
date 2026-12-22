// DIL Test's own suite, the failing half: every check failing, in a known
// way. check_output.cmake runs it and compares what it prints (and its JUnit,
// TAP and JSON) with expected/, and its exit code with the number of tests
// that must fail. Adding a line above a check moves its Loc: run
// tests/harness/selftest.ps1 -Update and review the diff.

#include "dil/test/dil_test.h"

#include "dil/runtime/dil_log.h"

#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Opaque
{
    int v;
    bool operator==(const Opaque& o) const { return v == o.v; }
};

void helper_that_fails()
{
    EXPECT_COMPARE(1, 2);
}
} // namespace

DIL_TEST(Fail, verify)
{
    VERIFY(1 + 1 == 3);
    VERIFY(false);   // never reached
}

DIL_TEST(Fail, verify2)
{
    VERIFY2(false, "the message says why");
}

DIL_TEST(Fail, compare_ints)
{
    COMPARE(2 + 2, 5);
}

DIL_TEST(Fail, compare_strings)
{
    const std::string got = "line\none \"quoted\"";
    COMPARE(got, "line\ntwo");
}

DIL_TEST(Fail, compare_doubles)
{
    COMPARE(0.1 + 0.2, 0.30001);
}

DIL_TEST(Fail, compare_vectors)
{
    COMPARE((std::vector<int>{ 1, 2, 3 }), (std::vector<int>{ 1, 2 }));
}

DIL_TEST(Fail, compare_without_printer)
{
    COMPARE(Opaque{ 1 }, Opaque{ 2 });
}

DIL_TEST(Fail, compare_near)
{
    COMPARE_NEAR(1.0, 1.5, 0.25);
}

DIL_TEST(Fail, compare_lt)
{
    COMPARE_LT(2, 1);
}

DIL_TEST(Fail, compare_ne)
{
    COMPARE_NE(std::string("same"), "same");
}

DIL_TEST(Fail, expect_carries_on)
{
    EXPECT(false);
    EXPECT_COMPARE(1, 2);
    EXPECT_GE(1, 2);
    EXPECT_NEAR(0.0, 1.0, 0.5);
    COMPARE(3, 3);   // still reached
    FAIL("and then an explicit failure");
}

DIL_TEST(Fail, helper_then_failed)
{
    helper_that_fails();
    if (dil::test::failed())
        return;
    FAIL("not reached: failed() said so");
}

DIL_TEST(Fail, xpass)
{
    EXPECT_FAIL("", "expected to fail, but it passes");
    COMPARE(1, 1);
}

DIL_TEST(Fail, xfail_abort_stops_without_failing)
{
    ::dil::test::detail::expect_fail("", "known; the rest is not run", true, DIL_TEST_LOC_);
    VERIFY(false);
    FAIL("not reached");
}

DIL_TEST(Fail, try_compare_times_out)
{
    int never = 0;
    TRY_COMPARE_TIMEOUT(never, 1, 20);
}

DIL_TEST(Fail, unexpected_exception)
{
    throw std::runtime_error("boom");
}

DIL_TEST(Fail, expect_log_never_logged)
{
    EXPECT_LOG(Warning, "never said");
    dil::log_warning("app", "said something else");   // printed, not failing
}

DIL_TEST(Fail, skip)
{
    SKIP("skipped on purpose");
}

//-----------------------------------------------------------------------------

namespace {
struct Row
{
    const char* tag;
    int         v;
};
} // namespace

DIL_TEST_ROWS(FailRows, one_row_fails, Row, { "good", 1 }, { "bad", 2 }, { "good2", 1 })
{
    COMPARE(row.v, 1);
}

DIL_TEST(FailRows, looped_rows)
{
    for (int i = 0; i < 3; ++i)
    {
        dil::test::set_row("row" + std::to_string(i));
        COMPARE(i < 2, true);
    }
}

//-----------------------------------------------------------------------------

DIL_FAIL_ON_WARNING(FailStrict);

DIL_TEST(FailStrict, warning_fails)
{
    dil::log_warning("app", "a warning nobody expected");
}

DIL_TEST(FailStrict, error_fails)
{
    dil::log_error("app", "an error nobody expected");
}

//-----------------------------------------------------------------------------

namespace {
int g_cleanups = 0;
struct InitFails : dil::test::Fixture
{
    void init() override { FAIL("init() failed"); }
    void cleanup() override { ++g_cleanups; }
};
} // namespace

DIL_TEST_F(InitFails, body_not_run)
{
    FAIL("the body ran");
}

namespace {
void suite_init_fails()
{
    FAIL("initTestCase failed");
}
void cleanup_fails()
{
    FAIL("cleanup() failed");
}
void suite_init_skips()
{
    SKIP("the whole suite is skipped");
}
} // namespace

DIL_TEST_SUITE_HOOKS(FailSuiteInit, &suite_init_fails, nullptr, nullptr, nullptr);
DIL_TEST(FailSuiteInit, not_run_a)
{
    FAIL("ran");
}
DIL_TEST(FailSuiteInit, not_run_b)
{
    FAIL("ran");
}

DIL_TEST_SUITE_HOOKS(SkipSuite, &suite_init_skips, nullptr, nullptr, nullptr);
DIL_TEST(SkipSuite, not_run_a)
{
    FAIL("ran");
}
DIL_TEST(SkipSuite, not_run_b)
{
    FAIL("ran");
}

DIL_TEST_SUITE_HOOKS(FailCleanup, nullptr, nullptr, nullptr, &cleanup_fails);
DIL_TEST(FailCleanup, passes_but_cleanup_fails)
{
    VERIFY(true);
}

DIL_TEST(Pass, one_that_passes)
{
    VERIFY(true);
    dil::log_info("app", "an info line, printed");
}
