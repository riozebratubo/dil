# dil::json::write and read (dil/json/dil_json_struct.h): a struct to JSON and back, for an
# app's C++. tests\dil-test.ps1 finds this through dil_add_test().
#
#   cmake -S tests/runtime-json-struct -B build/runtime-json-struct
#   cmake --build build/runtime-json-struct && ctest --test-dir build/runtime-json-struct --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(dil_runtime_json_struct CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(json_struct_test
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/json_struct_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/json_struct_probe.dil
    LABELS  runtime)
