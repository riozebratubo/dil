// DIL Test's proof for the other device path: a suite with no DIL
// screen, built as a real Android APK (dil_android_test_apk()) rather than a
// plain executable, so dil_test_android_main.cpp's android_main -> logcat
// redirect -> dil::test::run() -> "DIL_TEST_EXIT <n>" -> exit(n) sequence has
// something real to run. Kept beside t5device's plain-executable proof.
#include "dil/test/dil_test.h"

DIL_TEST(ApkSmoke, runs_at_all)
{
    COMPARE(2 + 2, 4);
}
