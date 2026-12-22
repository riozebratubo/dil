// The main() of a test program: runs what the command line selects and exits
// with the number of failed tests. See dil_test.h.

#include "dil/test/dil_test.h"

#if !defined(_WIN32)
#include <stdlib.h>
#include <unistd.h>
#endif

int main(int argc, char** argv)
{
#if !defined(_WIN32)
    // A program run inside the iOS simulator (tools/ios/sim-spawn.sh) starts in a directory of the simulator's: go back to
    // the one ctest chose, where the goldens are.
    if (const char* d = getenv("DIL_TEST_CWD"))
        if (chdir(d) != 0)
            return 2;
#endif
    return dil::test::run(argc, argv);
}
