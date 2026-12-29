# dil::fs (dil/runtime/dil_fs.h): the everyday file calls for an
# app's C++. tests\dil-test.ps1 finds this through dil_add_test().
#
#   cmake -S tests/runtime-fs -B build/runtime-fs
#   cmake --build build/runtime-fs && ctest --test-dir build/runtime-fs --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(dil_runtime_fs CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(fs_test
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/fs_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/fs_probe.dil
    LABELS  runtime)
