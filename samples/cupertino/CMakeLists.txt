#
# The Cupertino style's showcase: samples/demo's controls gallery built with
# STYLE cupertino (dil/controls/cupertino), iOS's look.
#
#     .\build.ps1 samples\cupertino -Install
#     .\build.ps1 samples\cupertino -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\cupertino
#
cmake_minimum_required(VERSION 3.22)
project(cupertino CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/cupertino.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/../demo/controls_gallery.dil
    STYLE   cupertino)
