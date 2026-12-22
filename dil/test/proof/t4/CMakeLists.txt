#
# goldens for the controls gallery (light and
# dark) and three of the samples, through Screen<T>::grab() (dil_test_grab.h).
#
#   cmake -S dil/test/proof/t4 -B build/dil-test-proof-t4
#   cmake --build build/dil-test-proof-t4 --config Release
#   ctest --test-dir build/dil-test-proof-t4 -C Release -L dil
#
# The first run has no goldens: build the exe, then run it once with
# -update-goldens before ctest, and commit dil/test/proof/t4/golden/*.png
# (reviewed like any other file).
#
#   build\dil-test-proof-t4\Release\t4_pictures.exe -update-goldens
#
cmake_minimum_required(VERSION 3.22)
project(dil_test_proof_t4 CXX)

get_filename_component(DIL_TEST_PROOF_T4_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${DIL_TEST_PROOF_T4_ROOT}/dil/CMakeLists.txt")

dil_add_test(t4_pictures
    SOURCES pictures_test.cpp
    DIL     "${DIL_TEST_PROOF_T4_ROOT}/samples/demo/controls_gallery.dil"
            "${DIL_TEST_PROOF_T4_ROOT}/samples/blank/blank.dil"
            "${DIL_TEST_PROOF_T4_ROOT}/samples/demo/stat_card.dil")
