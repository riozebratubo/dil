# Runtime item 10 (fixes 2026-10-19): ApplicationWindow size limits.
cmake_minimum_required(VERSION 3.22)
project(winlimits_probe CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(winlimits_probe
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/limits_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/limits_probe.dil)
