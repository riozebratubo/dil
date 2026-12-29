# dil::text (dil/runtime/dil_text.h): the everyday string operations for an
# app's C++. tests\dil-test.ps1 finds this through dil_add_test().
#
#   cmake -S tests/runtime-text -B build/runtime-text
#   cmake --build build/runtime-text && ctest --test-dir build/runtime-text --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(dil_runtime_text CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(text_test
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/text_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/text_probe.dil
    LABELS  runtime)
