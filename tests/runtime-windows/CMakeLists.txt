# dil::windows and the Windows global (2026-10-27): windows created while running, the registry,
# ownership, modality, requests and remembering. See windows_test.cpp.
cmake_minimum_required(VERSION 3.22)
project(windows_registry CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")
dil_add_test(windows_registry
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/windows_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/windows_probe.dil)
