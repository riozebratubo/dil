# Runtime item 4 (fixes 2026-10-19): Tumbler wrap: false opened past row 0.
cmake_minimum_required(VERSION 3.22)
project(tumbler_probe CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(tumbler_probe
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/tumbler_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/tumbler_probe.dil)
