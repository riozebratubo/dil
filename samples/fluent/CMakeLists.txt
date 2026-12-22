#
# The Fluent style's showcase: samples/demo's controls gallery built with
# STYLE fluent (dil/controls/fluent), Windows 11's look.
#
#     .\build.ps1 samples\fluent -Platform windows -Run   # WinUI's compact metrics
#     .\build.ps1 samples\fluent -Install                 # the same look, touch sized
#     .\tools\preview.ps1 -Project samples\fluent
#
cmake_minimum_required(VERSION 3.22)
project(fluent CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/fluent.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/../demo/controls_gallery.dil
    STYLE   fluent)
