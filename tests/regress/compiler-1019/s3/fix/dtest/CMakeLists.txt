# s3 fix round (dilc review 2026-10-19): the runtime checks of the s3 fixes.
#   cmake -S tests/regress/compiler-1019/s3/fix/dtest -B build/fix1019-s3/dtest -A x64
#   cmake --build build/fix1019-s3/dtest --config Release
#   ctest --test-dir build/fix1019-s3/dtest -C Release -L dil --output-on-failure
cmake_minimum_required(VERSION 3.22)
project(s3_runtime_tests CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")

dil_add_test(s3_runtime_test
    SOURCES s3_runtime_test.cpp
    DIL     "${CMAKE_CURRENT_LIST_DIR}/s3_runtime.dil")
