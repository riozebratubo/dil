# A probe (fluent's glyph x at desktopScale 0.95): samples/fluent with its first row's
# geometry logged (--log). The rdil twin is rdil's tools/fluent-probe.
#
# The Fluent style's showcase: samples/demo's controls gallery built with
# STYLE fluent (dil/controls/fluent), Windows 11's look.
#
#     .\build.ps1 samples\fluent -Platform windows -Run   # WinUI's compact metrics
#     .\build.ps1 samples\fluent -Install                 # the same look, touch sized
#     .\tools\preview.ps1 -Project samples\fluent
#
cmake_minimum_required(VERSION 3.22)
project(fluentprobe CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/fluent.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/controls_gallery.dil
    STYLE   fluent)
