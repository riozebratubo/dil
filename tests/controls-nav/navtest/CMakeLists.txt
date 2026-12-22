# Routes, the Navigator, created pages, several stacks, links
# and the persisted back stack, over a windowless dil::test::Screen.
#   .\tests\dil-test.ps1 -Filter dil-nav
cmake_minimum_required(VERSION 3.22)
project(dil_navtest CXX)
get_filename_component(DIL_NAVTEST_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${DIL_NAVTEST_ROOT}/dil/CMakeLists.txt")
dil_add_test(navtest
    SOURCES navtest_test.cpp
    DIL     "${CMAKE_CURRENT_LIST_DIR}/pages.dil"
            "${CMAKE_CURRENT_LIST_DIR}/shell.dil"
            "${CMAKE_CURRENT_LIST_DIR}/persist_shell.dil"
            "${CMAKE_CURRENT_LIST_DIR}/split_shell.dil"
            "${CMAKE_CURRENT_LIST_DIR}/window_shell.dil"
    ROUTES  "${CMAKE_CURRENT_LIST_DIR}/routes.nav"
    LINKS   "myapp:" "https://example.com/app")
