# `global X native "app::jobs"`, a function's own `native "app::f"`, and a
# handler's `when (...)`: body-less functions that call the app's C++ functions
# directly, and a handler that runs only for the events meant for it.
# tests\dil-test.ps1 finds this through dil_add_test().
#
#   cmake -S tests/lang-global-native -B build/lang-global-native
#   cmake --build build/lang-global-native && ctest --test-dir build/lang-global-native --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(dil_lang_global_native CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(global_native_test
    SOURCES  ${CMAKE_CURRENT_LIST_DIR}/global_native_test.cpp
    DIL      ${CMAKE_CURRENT_LIST_DIR}/native_probe.dil
    INCLUDES ${CMAKE_CURRENT_LIST_DIR}
    LABELS   lang)
