#
# DIL Graphics -- the graphics gallery: dashes, crossing fills, the new path
# elements, gradients, image sampling, layers, clips, blend modes, effects,
# ShaderEffect inputs, Canvas and perspective, one section each.
#
#     .\build.ps1 samples\gfx            # -> out\gfx.apk
#     .\tools\preview.ps1 -Project samples\gfx    # the same app on the desktop
#
cmake_minimum_required(VERSION 3.22)
project(gfx CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/gfx.dil)
