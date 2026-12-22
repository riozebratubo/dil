#pragma once

// GoogleTest's names over DIL Test, for code written against gtest: TEST,
// TEST_F with ::testing::Test (SetUp/TearDown, SetUpTestSuite/
// TearDownTestSuite), EXPECT_* and ASSERT_* with a message streamed after
// them, GTEST_SKIP, ADD_FAILURE, FAIL, SUCCEED, and InitGoogleTest +
// RUN_ALL_TESTS for a main() of its own (dil_test_main has one already).
//
// Not here: parameterised tests (TEST_P; DIL_TEST_ROWS is the DIL way),
// typed tests, death tests and GoogleMock.
//
// This takes over the short names DIL Test and gtest share (FAIL, EXPECT_NE,
// EXPECT_LT, ...) with gtest's meaning, which for the comparisons is the same.

#include "dil/test/dil_test.h"

#include <string>

namespace testing {

class Test : public ::dil::test::Fixture
{
public:
    virtual void SetUp() {}
    virtual void TearDown() {}
    static void  SetUpTestSuite() {}
    static void  TearDownTestSuite() {}

private:
    void init() final { SetUp(); }
    void cleanup() final { TearDown(); }
};

namespace dil_compat {

// What `<< ...` after a check collects; written as an INFO line under the
// failure it explains.
class Message
{
public:
    explicit Message(::dil::test::detail::Loc at, int kind = 0) : at_(at), kind_(kind) {}
    Message(const Message&) = delete;
    ~Message()
    {
        switch (kind_)
        {
        case 1: ::dil::test::detail::fail(text_.empty() ? std::string("Failed") : text_, at_); break;
        case 2: ::dil::test::detail::skip(text_, at_); break;
        default:
            if (!text_.empty())
                ::dil::test::detail::note(text_, at_);
        }
    }
    template <typename T>
    Message& operator<<(const T& v)
    {
        if constexpr (::dil::test::detail::is_stringish_v<std::decay_t<T>>)
            text_ += ::dil::test::detail::as_view(v);
        else if constexpr (std::is_array_v<T>)
            text_ += ::dil::test::detail::as_view((const char*)v);
        else
            text_ += ::dil::test::show(v);
        return *this;
    }

private:
    ::dil::test::detail::Loc at_;
    int                      kind_;
    std::string              text_;
};

// `return Return() = Message(...) << ...;` in a void function: operator=
// yields void, so the streamed message is taken before the return happens.
struct Return
{
    void operator=(const Message&) {}
};

struct SuiteHooks
{
    SuiteHooks(const char* suite, void (*up)(), void (*down)())
    {
        ::dil::test::detail::SuiteHooks& h = ::dil::test::detail::hooks(suite);
        if (up != &Test::SetUpTestSuite)
            h.init_suite = up;
        if (down != &Test::TearDownTestSuite)
            h.cleanup_suite = down;
    }
};

inline int    g_argc = 0;
inline char** g_argv = nullptr;

} // namespace dil_compat

inline void InitGoogleTest(int* argc, char** argv)
{
    dil_compat::g_argc = argc ? *argc : 0;
    dil_compat::g_argv = argv;
}
inline void InitGoogleTest() {}

} // namespace testing

inline int RUN_ALL_TESTS()
{
    static char  name[] = "tests";
    static char* none[] = { name, nullptr };
    return ::testing::dil_compat::g_argv ? ::dil::test::run(::testing::dil_compat::g_argc, ::testing::dil_compat::g_argv)
                                         : ::dil::test::run(1, none);
}

#define DIL_GTEST_BLOCKER_ \
    switch (0)             \
    case 0:                \
    default:

// A check that failed carries on (EXPECT) or returns (ASSERT); either way what
// is streamed after it is written under the failure.
#define DIL_GTEST_EXPECT_(ok_expr) \
    DIL_GTEST_BLOCKER_             \
    if (ok_expr)                   \
        ;                          \
    else                           \
        ::testing::dil_compat::Message(DIL_TEST_LOC_)
#define DIL_GTEST_ASSERT_(ok_expr) \
    DIL_GTEST_BLOCKER_             \
    if (ok_expr)                   \
        ;                          \
    else                           \
        return ::testing::dil_compat::Return() = ::testing::dil_compat::Message(DIL_TEST_LOC_)

#define DIL_GTEST_TRUE_(c) ::dil::test::detail::verify(static_cast<bool>(c), #c, nullptr, DIL_TEST_LOC_)
#define DIL_GTEST_FALSE_(c) ::dil::test::detail::verify(!static_cast<bool>(c), "!(" #c ")", nullptr, DIL_TEST_LOC_)
#define DIL_GTEST_EQ_(a, b) ::dil::test::detail::compare((a), (b), #a, #b, DIL_TEST_LOC_)
#define DIL_GTEST_OP_(op, a, b) \
    ::dil::test::detail::compare_op(::dil::test::detail::Op::op, (a), (b), #a, #b, DIL_TEST_LOC_)
#define DIL_GTEST_NEAR_(a, b, eps) ::dil::test::detail::compare_near((a), (b), (eps), #a, #b, DIL_TEST_LOC_)
#define DIL_GTEST_STREQ_(a, b)                                                                  \
    ::dil::test::detail::compare(std::string_view((a) ? (a) : ""), std::string_view((b) ? (b) : ""), #a, #b, \
                                 DIL_TEST_LOC_)
#define DIL_GTEST_STRNE_(a, b)                                                                  \
    ::dil::test::detail::compare_op(::dil::test::detail::Op::Ne, std::string((a) ? (a) : ""),   \
                                    std::string((b) ? (b) : ""), #a, #b, DIL_TEST_LOC_)

#undef FAIL
#undef EXPECT_NE
#undef EXPECT_LT
#undef EXPECT_LE
#undef EXPECT_GT
#undef EXPECT_GE
#undef EXPECT_NEAR

#define TEST(suite, name) DIL_TEST(suite, name)
// SetUpTestSuite/TearDownTestSuite are usually protected: their addresses are
// taken from inside a class derived from the fixture, where that is allowed.
#define TEST_F(fixture, name)                                                                     \
    struct fixture##__##name##_GTestHooks : fixture                                               \
    {                                                                                             \
        static bool reg()                                                                         \
        {                                                                                         \
            ::testing::dil_compat::SuiteHooks(#fixture, &fixture##__##name##_GTestHooks::SetUpTestSuite, \
                                              &fixture##__##name##_GTestHooks::TearDownTestSuite); \
            return true;                                                                          \
        }                                                                                         \
    };                                                                                            \
    static const bool DIL_TEST_UNIQUE_(dil_gtest_hooks_##fixture##name) =                         \
        fixture##__##name##_GTestHooks::reg();                                                    \
    DIL_TEST_F(fixture, name)

#define EXPECT_TRUE(c) DIL_GTEST_EXPECT_(DIL_GTEST_TRUE_(c))
#define EXPECT_FALSE(c) DIL_GTEST_EXPECT_(DIL_GTEST_FALSE_(c))
#define EXPECT_EQ(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_EQ_(a, b))
#define EXPECT_NE(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_OP_(Ne, a, b))
#define EXPECT_LT(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_OP_(Lt, a, b))
#define EXPECT_LE(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_OP_(Le, a, b))
#define EXPECT_GT(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_OP_(Gt, a, b))
#define EXPECT_GE(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_OP_(Ge, a, b))
#define EXPECT_NEAR(a, b, eps) DIL_GTEST_EXPECT_(DIL_GTEST_NEAR_(a, b, eps))
#define EXPECT_FLOAT_EQ(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_EQ_((float)(a), (float)(b)))
#define EXPECT_DOUBLE_EQ(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_EQ_((double)(a), (double)(b)))
#define EXPECT_STREQ(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_STREQ_(a, b))
#define EXPECT_STRNE(a, b) DIL_GTEST_EXPECT_(DIL_GTEST_STRNE_(a, b))

#define ASSERT_TRUE(c) DIL_GTEST_ASSERT_(DIL_GTEST_TRUE_(c))
#define ASSERT_FALSE(c) DIL_GTEST_ASSERT_(DIL_GTEST_FALSE_(c))
#define ASSERT_EQ(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_EQ_(a, b))
#define ASSERT_NE(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_OP_(Ne, a, b))
#define ASSERT_LT(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_OP_(Lt, a, b))
#define ASSERT_LE(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_OP_(Le, a, b))
#define ASSERT_GT(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_OP_(Gt, a, b))
#define ASSERT_GE(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_OP_(Ge, a, b))
#define ASSERT_NEAR(a, b, eps) DIL_GTEST_ASSERT_(DIL_GTEST_NEAR_(a, b, eps))
#define ASSERT_FLOAT_EQ(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_EQ_((float)(a), (float)(b)))
#define ASSERT_DOUBLE_EQ(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_EQ_((double)(a), (double)(b)))
#define ASSERT_STREQ(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_STREQ_(a, b))
#define ASSERT_STRNE(a, b) DIL_GTEST_ASSERT_(DIL_GTEST_STRNE_(a, b))

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#define DIL_GTEST_THROWS_(stmt, type) \
    [&]() -> bool {                   \
        try                           \
        {                             \
            stmt;                     \
        }                             \
        catch (const type&)           \
        {                             \
            return true;              \
        }                             \
        catch (...)                   \
        {                             \
        }                             \
        return false;                 \
    }()
#define DIL_GTEST_NO_THROW_(stmt) \
    [&]() -> bool {               \
        try                       \
        {                         \
            stmt;                 \
        }                         \
        catch (...)               \
        {                         \
            return false;         \
        }                         \
        return true;              \
    }()
#define EXPECT_THROW(stmt, type)                                                                  \
    DIL_GTEST_EXPECT_(::dil::test::detail::verify(DIL_GTEST_THROWS_(stmt, type), #stmt " throws " #type, nullptr, \
                                                  DIL_TEST_LOC_))
#define ASSERT_THROW(stmt, type)                                                                  \
    DIL_GTEST_ASSERT_(::dil::test::detail::verify(DIL_GTEST_THROWS_(stmt, type), #stmt " throws " #type, nullptr, \
                                                  DIL_TEST_LOC_))
#define EXPECT_NO_THROW(stmt)                                                                     \
    DIL_GTEST_EXPECT_(::dil::test::detail::verify(DIL_GTEST_NO_THROW_(stmt), #stmt " does not throw", nullptr, \
                                                  DIL_TEST_LOC_))
#define ASSERT_NO_THROW(stmt)                                                                     \
    DIL_GTEST_ASSERT_(::dil::test::detail::verify(DIL_GTEST_NO_THROW_(stmt), #stmt " does not throw", nullptr, \
                                                  DIL_TEST_LOC_))
#endif

#define ADD_FAILURE() ::testing::dil_compat::Message(DIL_TEST_LOC_, 1)
#define FAIL() return ::testing::dil_compat::Return() = ::testing::dil_compat::Message(DIL_TEST_LOC_, 1)
#define GTEST_SKIP() return ::testing::dil_compat::Return() = ::testing::dil_compat::Message(DIL_TEST_LOC_, 2)
#define SUCCEED() ((void)0)
