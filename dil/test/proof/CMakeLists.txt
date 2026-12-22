#
# DIL Test's CMake smoke test: dil_add_test(... DIL ...), the
# officially supported way to build a UI test (see dil/test/dil_test.cmake).
# The four ported proof suites use the older, hand-rolled dilc+cl scripts
# next to them instead (they predate this and needed exact control over
# which runtime files got linked, notably req_element_dtest's fake network
# backend), but dil_add_test's own DIL path needs its own proof too.
#
#   cmake -S dil/test/proof -B build/dil-test-proof -G "Visual Studio 18 2026"
#   cmake --build build/dil-test-proof --config Release
#   ctest --test-dir build/dil-test-proof -C Release -L dil
#
cmake_minimum_required(VERSION 3.22)
project(dil_test_proof CXX)

get_filename_component(DIL_TEST_PROOF_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${DIL_TEST_PROOF_ROOT}/dil/CMakeLists.txt")

# ACCESSIBILITY: the self-test finds things by role: and name:, which only a
# screen that keeps its Accessible.* has (dil/cmake/dil_a11y.cmake).
dil_add_test(harness_selftest_cmake
    ACCESSIBILITY
    SOURCES harness_selftest_test.cpp
    DIL     harness-selftest.dil)
