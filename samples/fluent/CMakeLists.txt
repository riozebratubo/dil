#
# The Fluent style's showcase: samples/demo's controls gallery built with
# STYLE fluent (dil/controls/fluent), Windows 11's look.
#
#     .\build.ps1 samples\fluent -Platform windows -Run   # WinUI's compact metrics
#     .\build.ps1 samples\fluent -Install                 # the same look, touch sized
#     .\tools\preview.ps1 -Project samples\fluent
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(fluent CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/fluent.dil
            ${DIL_DIR}/../samples/demo/controls_gallery.dil
    STYLE   fluent)
