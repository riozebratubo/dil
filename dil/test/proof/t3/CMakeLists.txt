#
# One TestCase .test.dil per v8-v10 area (states,
# a model view, a control), each with no C++ sources of its own -- dilc's own
# registration glue is the suite. See dil/test/dil_test_case.h.
#
#   cmake -S dil/test/proof/t3 -B build/dil-test-proof-t3
#   cmake --build build/dil-test-proof-t3 --config Release
#   ctest --test-dir build/dil-test-proof-t3 -C Release -L dil
#
cmake_minimum_required(VERSION 3.22)
project(dil_test_proof_t3 CXX)

get_filename_component(DIL_TEST_PROOF_T3_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${DIL_TEST_PROOF_T3_ROOT}/dil/CMakeLists.txt")

dil_add_test(t3_states     DIL states.test.dil)
dil_add_test(t3_model_view DIL model_view.test.dil)
dil_add_test(t3_control    DIL control.test.dil)
