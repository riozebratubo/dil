// compat/qtest.h over DIL Test: the Qt names, passing. (compat/gtest.h has
// its own programs; the two do not share a translation unit, since gtest's
// FAIL() is not DIL Test's FAIL(msg).)

#include "dil/test/compat/qtest.h"

#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"

#include <string>
#include <vector>

namespace {
int g_init = 0, g_cleanup = 0, g_suite = 0;
void initTestCase() { ++g_suite; }
void cleanupTestCase() {}
void init() { ++g_init; }
void cleanup() { ++g_cleanup; }
} // namespace

DIL_QTEST_HOOKS(&initTestCase, &cleanupTestCase, &init, &cleanup);

DIL_QTEST(qt_checks)
{
    QVERIFY(g_suite >= 1);
    QCOMPARE(g_init, g_cleanup + 1);
    QVERIFY(true);
    QVERIFY2(true, "x");
    QCOMPARE(std::string("a"), "a");
    QCOMPARE_EQ(1, 1);
    QCOMPARE_NE(1, 2);
    QCOMPARE_LT(1, 2);
    QCOMPARE_LE(1, 1);
    QCOMPARE_GT(2, 1);
    QCOMPARE_GE(2, 2);
}

DIL_QTEST(qt_rows_in_a_loop)
{
    const std::vector<int> in = { 1, 2, 3 };
    for (int v : in)
    {
        QTEST_ROW(std::to_string(v));
        QVERIFY(v > 0);
    }
}

DIL_QTEST(qt_expect_fail)
{
    QEXPECT_FAIL("", "known", Continue);
    QCOMPARE(1, 2);
    QEXPECT_FAIL("", "known, stops here", Abort);
    QVERIFY(false);
    QFAIL("not reached");
}

DIL_QTEST(qt_try_and_wait)
{
    bool done = false;
    dil::after(5, [&] { done = true; });
    QTRY_VERIFY(done);
    QTRY_COMPARE_WITH_TIMEOUT(done, true, 100);
    QTest::qWait(1);
}

DIL_QTEST(qt_ignore_message)
{
    QTest::ignoreMessage(QtWarningMsg, "exact warning");
    dil::log_warning("app", "exact warning");
}

DIL_QTEST(qt_benchmark)
{
    int n = 0;
    QBENCHMARK
    {
        ++n;
    }
    QVERIFY(n > 0);
}

DIL_QTEST(qt_skip)
{
    QSKIP("skipped the Qt way");
}
