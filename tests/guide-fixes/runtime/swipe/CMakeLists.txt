# SwipeDelegate fixes 2026-10-19 (runtime items 2, 3).
cmake_minimum_required(VERSION 3.22)
project(swipe_fix_probe CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(swipe_fix_probe DIL ${CMAKE_CURRENT_LIST_DIR}/delegate_tap.test.dil)
