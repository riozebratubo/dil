#
# The Material You style's showcase: samples/demo's controls gallery built with
# STYLE materialyou (dil/controls/materialyou), Material 3 Expressive with dynamic colour.
#
#     .\build.ps1 samples\materialyou -Install
#     .\build.ps1 samples\materialyou -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\materialyou
#
cmake_minimum_required(VERSION 3.22)
project(materialyou CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/materialyou.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/../demo/controls_gallery.dil
    STYLE   materialyou
    # The opt-in Roboto Flex (dil/fonts/roboto-flex/README.md).
    FONTS   ${CMAKE_CURRENT_SOURCE_DIR}/../../dil/fonts/roboto-flex)
