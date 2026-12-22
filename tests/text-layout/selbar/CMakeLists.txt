# The text selection bar in the active language, as a picture.
#   .\tests\dil-test.ps1 -Filter selbar
cmake_minimum_required(VERSION 3.22)
project(dil_selbar CXX)
get_filename_component(DIL_SELBAR_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${DIL_SELBAR_ROOT}/dil/CMakeLists.txt")
dil_add_test(selbar
    SOURCES selbar_test.cpp
    DIL     "${CMAKE_CURRENT_LIST_DIR}/selbar.dil")
