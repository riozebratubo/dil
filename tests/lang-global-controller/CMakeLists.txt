# `global X controller` (2026-11-30): a global's body-less functions go to an
# object the app registers through the XController interface dilc writes.
# tests\dil-test.ps1 finds this through dil_add_test().
#
#   cmake -S tests/lang-global-controller -B build/lang-global-controller
#   cmake --build build/lang-global-controller && ctest --test-dir build/lang-global-controller --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(dil_lang_global_controller CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(global_controller_test
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/global_controller_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/controller_probe.dil
    LABELS  lang)
