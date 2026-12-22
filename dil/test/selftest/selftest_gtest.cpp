// compat/gtest.h over DIL Test: GoogleTest's names, passing, with its own
// main() the gtest way (NO_MAIN).

#include "dil/test/compat/gtest.h"

#include <stdexcept>
#include <string>

TEST(GTest, basic_checks)
{
    EXPECT_TRUE(true) << "never shown";
    EXPECT_FALSE(false);
    EXPECT_EQ(2, 1 + 1);
    EXPECT_NE(1, 2);
    EXPECT_LT(1, 2);
    EXPECT_LE(1, 1);
    EXPECT_GT(2, 1);
    EXPECT_GE(2, 2);
    EXPECT_NEAR(1.0, 1.1, 0.2);
    EXPECT_FLOAT_EQ(0.1f + 0.2f, 0.3f);
    EXPECT_DOUBLE_EQ(0.1 + 0.2, 0.3);
    EXPECT_STREQ("abc", std::string("abc").c_str());
    EXPECT_STRNE("abc", "abd");
    ASSERT_TRUE(true);
    ASSERT_EQ(std::string("x"), "x") << "with " << 2 << " parts";
    SUCCEED();
}

TEST(GTest, exceptions)
{
    EXPECT_THROW(throw std::runtime_error("x"), std::runtime_error);
    ASSERT_THROW(throw std::logic_error("y"), std::logic_error);
    EXPECT_NO_THROW((void)0);
    ASSERT_NO_THROW((void)0);
}

TEST(GTest, skip)
{
    GTEST_SKIP() << "skipped the gtest way";
    ADD_FAILURE() << "not reached";
}

namespace {
int g_suite = 0;
}

class Env : public ::testing::Test
{
protected:
    static void SetUpTestSuite() { ++g_suite; }
    static void TearDownTestSuite() { --g_suite; }
    void        SetUp() override { value = 5; }
    void        TearDown() override { value = -1; }
    int         value = 0;
};

TEST_F(Env, setup_ran)
{
    EXPECT_EQ(value, 5);
    EXPECT_EQ(g_suite, 1);
}

TEST_F(Env, fresh_each_time)
{
    ASSERT_EQ(value, 5);
    value = 9;
}

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
