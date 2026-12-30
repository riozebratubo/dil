# The software renderer against a GPU backend, on whole screens.
#
# One program, soft_shots, draws pages of the sample apps and writes each as a
# PNG. Built twice -- with -DDIL_SOFT=ON (dil/render/dil_soft.cpp draws them)
# and without (OpenGL does) -- the two sets are the same screens by the two
# renderers, and tests/soft-render/compare.py says how far apart they are.
#
#   .\tests\soft-render\soft-shots.ps1        builds both, runs both, compares
cmake_minimum_required(VERSION 3.22)
project(soft_shots CXX C)

get_filename_component(HERE "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(REPO "${HERE}/../.." ABSOLUTE)

include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

if(NOT SOFT_SHOT_DIR)
    set(SOFT_SHOT_DIR "${CMAKE_BINARY_DIR}/shots")
endif()
file(MAKE_DIRECTORY "${SOFT_SHOT_DIR}")

dil_add_test(soft_shots
    SOURCES  soft_shots.cpp
    DIL      "${REPO}/samples/controlsgallery/gallery.dil"
             "${REPO}/samples/effects/effects.dil"
             "${REPO}/samples/gfx/gfx.dil")
target_compile_definitions(soft_shots PRIVATE SOFT_SHOT_DIR="${SOFT_SHOT_DIR}")
