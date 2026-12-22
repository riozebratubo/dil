# AnimatedImage drawn as an Image draws (review 2026-11-03e): fillMode's tiles,
# which dilc takes for an AnimatedImage and which painted one stretched frame.
# See animated_tile_test.cpp; tests\dil-test.ps1 finds it through dil_add_test().
cmake_minimum_required(VERSION 3.22)
project(animated_tile CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(animated_tile
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/animated_tile_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/animated_tile.dil)
