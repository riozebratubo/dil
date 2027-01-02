#
# DIL Graphics -- the graphics gallery: dashes, crossing fills, the new path
# elements, gradients, image sampling, layers, clips, blend modes, effects,
# ShaderEffect inputs, Canvas and perspective, one section each.
#
#     .\build.ps1 samples\gfx            # -> out\gfx.apk
#     .\tools\preview.ps1 -Project samples\gfx    # the same app on the desktop
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(gfx CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/gfx.dil)
