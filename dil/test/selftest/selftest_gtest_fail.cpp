// compat/gtest.h failing: what a streamed message looks like under a failure,
// and that ASSERT_ stops where EXPECT_ carries on. Output compared with
// expected/.

#include "dil/test/compat/gtest.h"

#include <string>

TEST(GTestFail, expect_then_assert)
{
    const int answer = 41;
    EXPECT_EQ(answer, 42) << "the answer was " << answer;
    EXPECT_TRUE(answer > 100) << "carries on";
    ASSERT_STREQ("abc", "abd") << "stops here";
    ADD_FAILURE() << "not reached";
}

TEST(GTestFail, add_failure_and_fail)
{
    ADD_FAILURE() << "added, and on we go";
    FAIL() << "and stop";
}
