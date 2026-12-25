#
# The neu style's showcase: samples/demo's controls gallery built with
# STYLE neu (dil/controls/neu), a neumorphic material: soft raised and carved
# surfaces lit by one lamp.
#
#     .\build.ps1 samples\neu -Install
#     .\build.ps1 samples\neu -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\neu
#
cmake_minimum_required(VERSION 3.22)
project(neu CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/neu.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/../demo/controls_gallery.dil
    STYLE   neu)
