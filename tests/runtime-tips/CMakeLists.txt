# The attached ToolTip's hosts (2026-11-17): one shared tip a window, an item's
# tip shown by its own window's host. See tips_test.cpp. The probe links the
# real runtime and compiles window.dil with its shared tip.
cmake_minimum_required(VERSION 3.22)
project(runtime_tips CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(runtime_tips
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/tips_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/tips_probe.dil)
