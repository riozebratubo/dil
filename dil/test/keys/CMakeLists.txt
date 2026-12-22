#
# The shortcut modifier tables: Ctrl is the platform's command key,
# the Control key everywhere but the Mac, where it is Command and Meta is Control. A desktop suite with no DIL.
#
cmake_minimum_required(VERSION 3.20)
project(dil_test_keys CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(keys_test SOURCES keys_test.cpp LABELS keys)
