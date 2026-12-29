# dil::fmt (dil/runtime/dil_fmt.h): text with values in it for an app's C++,
# its `{}` writing what "{value}" writes in a .dil (fmt_probe.dil is that
# side). tests\dil-test.ps1 finds this through dil_add_test().
#
#   cmake -S tests/runtime-fmt -B build/runtime-fmt
#   cmake --build build/runtime-fmt && ctest --test-dir build/runtime-fmt --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(dil_runtime_fmt CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(fmt_test
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/fmt_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/fmt_probe.dil
    LABELS  runtime)
