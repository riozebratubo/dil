# dil::search (dil/search/dil_search.h): a typed needle matched against a name
# and scored, under both of its given sets of rules. No DIL, no window.
#   .\tests\dil-test.ps1 -Filter search
cmake_minimum_required(VERSION 3.22)
project(dil_search_test CXX)
get_filename_component(DIL_SEARCH_TEST_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${DIL_SEARCH_TEST_ROOT}/dil/CMakeLists.txt")
dil_add_test(search_test
    SOURCES  search_test.cpp
    INCLUDES "${DIL_SEARCH_TEST_ROOT}")
