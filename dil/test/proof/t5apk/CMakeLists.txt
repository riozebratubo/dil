#
# DIL Test's proof for dil_android_test_apk(): a trivial suite with
# no DIL screen, built as a real Android APK to check the function itself --
# android_native_app_glue, dil_test_android_main.cpp, the link flags -- rather
# than any test-writing concern. Cross-build only (compile-only) is what this
# session verified; installing and running it on the phone is the user's own
# step, same as every other device path in this project:
#
#   cmake -S dil/test/proof/t5apk -B build/arm64-v8a-devtest-t5apk -G Ninja ^
#       -DCMAKE_TOOLCHAIN_FILE=%NDK%/build/cmake/android.toolchain.cmake ^
#       -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static
#   cmake --build build/arm64-v8a-devtest-t5apk
#   .\build.ps1 -Project dil\test\proof\t5apk -Install
#
cmake_minimum_required(VERSION 3.22)
project(dil_test_proof_t5apk CXX)

get_filename_component(DIL_TEST_PROOF_T5APK_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${DIL_TEST_PROOF_T5APK_ROOT}/dil/test/dil_test.cmake")

dil_android_test_apk(apk_smoke SOURCES apk_smoke_test.cpp)
