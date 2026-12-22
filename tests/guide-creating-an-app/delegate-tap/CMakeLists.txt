# Probe: does a control inside a delegate's contentItem get its own tap?
cmake_minimum_required(VERSION 3.22)
project(delegate_tap_probe CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(delegate_tap_probe DIL ${CMAKE_CURRENT_LIST_DIR}/delegate_tap.test.dil)
