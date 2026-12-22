# Canvas image data a script sizes (review 2026-11-03e): createImageData and
# getImageData with a size too large to hold, or NaN, give empty image data
# instead of an int made of a float past INT_MAX and an allocation that aborts.
# See canvas_limits_test.cpp; tests\dil-test.ps1 finds it through dil_add_test().
cmake_minimum_required(VERSION 3.22)
project(canvas_limits CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(canvas_limits
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/canvas_limits_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/canvas_limits.dil)
