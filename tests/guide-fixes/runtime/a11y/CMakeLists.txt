# Runtime item 5 (fixes 2026-10-19): hidden pages out of the accessibility tree.
cmake_minimum_required(VERSION 3.22)
project(a11y_pages_probe CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(a11y_pages_probe ACCESSIBILITY
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/pages_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/pages.dil)
