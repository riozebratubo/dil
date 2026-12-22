#pragma once

// QtTest's names over DIL Test, for suites ported from Qt: QVERIFY, QCOMPARE,
// QTRY_*, QSKIP, QFAIL, QEXPECT_FAIL, QBENCHMARK, QTest::qWait,
// QTest::ignoreMessage and QTest::failOnWarning.
//
// Qt finds a suite's test functions through moc; a port registers each one:
//
//     DIL_QTEST(parses_empty_file) { QVERIFY(parse("").empty()); }
//     DIL_QTEST_HOOKS(initTestCase, cleanupTestCase, init, cleanup);   // any may be nullptr
//
// The suite is named after the source file (tst_parser.cpp: tst_parser).
// Data rows looped over inside a function are named with QTEST_ROW("tag"),
// which is what a failure then names; DIL_TEST_ROWS is the registered kind.

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_spy.h"

#include <string>

#define DIL_QTEST(name)                                                                           \
    static void name();                                                                           \
    static ::dil::test::detail::Registrar DIL_TEST_UNIQUE_(dil_qtest_reg_##name)(                 \
        ::dil::test::detail::plain_test(::dil::test::detail::suite_from_file(__FILE__), #name,    \
                                        __FILE__, __LINE__, &name));                              \
    static void name()

#define DIL_QTEST_HOOKS(init_suite, cleanup_suite, init, cleanup)                                 \
    static ::dil::test::detail::HooksRegistrar DIL_TEST_UNIQUE_(dil_qtest_hooks_)(                \
        ::dil::test::detail::suite_from_file(__FILE__), init_suite, cleanup_suite, init, cleanup)

#define QTEST_ROW(tag) ::dil::test::set_row(tag)

#define QVERIFY(cond) DIL_VERIFY(cond)
#define QVERIFY2(cond, msg) DIL_VERIFY2(cond, msg)
#define QCOMPARE(actual, expected) DIL_COMPARE(actual, expected)
#define QCOMPARE_EQ(actual, expected) DIL_COMPARE(actual, expected)
#define QCOMPARE_NE(actual, expected) DIL_COMPARE_NE(actual, expected)
#define QCOMPARE_LT(actual, expected) DIL_COMPARE_LT(actual, expected)
#define QCOMPARE_LE(actual, expected) DIL_COMPARE_LE(actual, expected)
#define QCOMPARE_GT(actual, expected) DIL_COMPARE_GT(actual, expected)
#define QCOMPARE_GE(actual, expected) DIL_COMPARE_GE(actual, expected)
#define QTRY_VERIFY(cond) DIL_TRY_VERIFY(cond)
#define QTRY_VERIFY_WITH_TIMEOUT(cond, ms) DIL_TRY_VERIFY_TIMEOUT(cond, ms)
#define QTRY_VERIFY2(cond, msg) DIL_TRY_VERIFY(cond)
#define QTRY_COMPARE(actual, expected) DIL_TRY_COMPARE(actual, expected)
#define QTRY_COMPARE_WITH_TIMEOUT(actual, expected, ms) DIL_TRY_COMPARE_TIMEOUT(actual, expected, ms)
#define QSKIP(why) DIL_SKIP(why)
#define QFAIL(msg) DIL_FAIL(msg)
#define QBENCHMARK DIL_BENCH_LOOP

namespace QTest {

enum TestFailMode
{
    Abort = 1,
    Continue = 2,
};

inline void qWait(int ms) { ::dil::test::wait(ms); }

inline void failOnWarning() { ::dil::test::fail_on_warning(true); }

} // namespace QTest

#define QEXPECT_FAIL(row, why, mode)                                                              \
    ::dil::test::detail::expect_fail((row), (why), QTest::mode == QTest::Abort, DIL_TEST_LOC_)

// Qt's message types, for QTest::ignoreMessage.
enum QtMsgType
{
    QtDebugMsg,
    QtWarningMsg,
    QtCriticalMsg,
    QtFatalMsg,
    QtInfoMsg,
};

namespace QTest {

inline ::dil::LogLevel dil_level(QtMsgType t)
{
    switch (t)
    {
    case QtDebugMsg: return ::dil::LogLevel::Debug;
    case QtInfoMsg: return ::dil::LogLevel::Info;
    case QtWarningMsg: return ::dil::LogLevel::Warning;
    case QtCriticalMsg:
    case QtFatalMsg: return ::dil::LogLevel::Error;
    }
    return ::dil::LogLevel::Warning;
}

// The exact text, as Qt's string overload takes it.
inline void ignoreMessage(QtMsgType type, const char* text)
{
    ::dil::test::detail::expect_log(dil_level(type), text, false, ::dil::test::detail::Loc{ "", 0 });
}

} // namespace QTest
