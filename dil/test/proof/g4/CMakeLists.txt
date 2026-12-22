#
# A proof: wavy progress and the loading indicator, in the
# Material You style.
#
#   .\tools\gaps2\build-proof.ps1 -Name g4
#
cmake_minimum_required(VERSION 3.22)
project(dil_test_proof_g4 CXX)

get_filename_component(DIL_TEST_PROOF_G4_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${DIL_TEST_PROOF_G4_ROOT}/dil/CMakeLists.txt")

dil_add_test(g4_expressive SOURCES g4_test.cpp DIL expressive.dil DIL_STYLE materialyou)
target_compile_definitions(g4_expressive PRIVATE G4_GOLDEN="${CMAKE_CURRENT_LIST_DIR}/golden/")
