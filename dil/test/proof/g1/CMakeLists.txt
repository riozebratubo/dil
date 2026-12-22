#
# A proof: SignalSpy, selectors, test action
# names, fuzzyCompare/ignoreWarning and benchmarks, in DIL and in C++.
#
#   cmake -S dil/test/proof/g1 -B build/dil-test-proof-g1
#   cmake --build build/dil-test-proof-g1 --config Release
#   ctest --test-dir build/dil-test-proof-g1 -C Release -L dil
#
cmake_minimum_required(VERSION 3.22)
project(dil_test_proof_g1 CXX)

get_filename_component(DIL_TEST_PROOF_G1_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${DIL_TEST_PROOF_G1_ROOT}/dil/CMakeLists.txt")

dil_add_test(g1_spy    DIL counter.dil spy.test.dil)
dil_add_test(g1_screen SOURCES g1_screen_test.cpp DIL counter.dil)
