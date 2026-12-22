# `global X reflect` (2026-11-30): a global's property table, the one the
# preview's panel uses, built in every build and reached as X::reflection().
# tests\dil-test.ps1 finds this through dil_add_test().
#
# (A dil_add_test build has DIL_TEST_HOOKS on, so this checks what the table
# does; an app built without hooks -- an app's shell, its Cfg -- is what
# checks that it is there without them.)
#
#   cmake -S tests/lang-global-reflect -B build/lang-global-reflect
#   cmake --build build/lang-global-reflect && ctest --test-dir build/lang-global-reflect --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(dil_lang_global_reflect CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(global_reflect_test
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/global_reflect_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/reflect_probe.dil
    LABELS  lang)
