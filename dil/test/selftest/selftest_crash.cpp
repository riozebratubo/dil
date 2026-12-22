// A test that brings the process down: the runner must still say which one
// it was, with the totals so far, and exit non-zero.
//   Crash/abort  -- std::abort(); its output is compared with expected/
//   Crash/segv   -- a write through a null pointer; checked for the FAIL! line

#include "dil/test/dil_test.h"

#include <cstdlib>

DIL_TEST(Crash, passes_first)
{
    VERIFY(true);
}

DIL_TEST(Crash, abort)
{
    std::abort();
}

DIL_TEST(Crash, segv)
{
    volatile int* p = nullptr;
    *p = 1;
}
