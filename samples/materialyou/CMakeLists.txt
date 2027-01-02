#
# The Material You style's showcase: samples/demo's controls gallery built with
# STYLE materialyou (dil/controls/materialyou), Material 3 Expressive with dynamic colour.
#
#     .\build.ps1 samples\materialyou -Install
#     .\build.ps1 samples\materialyou -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\materialyou
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(materialyou CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/materialyou.dil
            ${DIL_DIR}/../samples/demo/controls_gallery.dil
    STYLE   materialyou
    # The opt-in Roboto Flex (dil/fonts/roboto-flex/README.md).
    FONTS   ${DIL_DIR}/fonts/roboto-flex)
