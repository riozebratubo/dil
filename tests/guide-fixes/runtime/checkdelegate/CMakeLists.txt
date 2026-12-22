# Runtime item 9 (fixes 2026-10-19): an elided CheckDelegate's box in line.
cmake_minimum_required(VERSION 3.22)
project(checkdelegate_elide_probe CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(checkdelegate_elide_probe
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/elide_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/elide_probe.dil)
