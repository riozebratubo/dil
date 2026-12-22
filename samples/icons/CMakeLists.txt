#
# Icons -- SVG pictures in a DIL app.
#
#     .\build.ps1 samples\icons            # -> out\icons.apk
#     .\build.ps1 samples\icons -Install
#     .\tools\preview.ps1 -Project samples\icons    # the same app on the desktop
#
# dilc compiles each .svg to paths at build time: nothing is decoded or
# uploaded at run time, and the picture is as sharp at 16 dp as at 128.
#
cmake_minimum_required(VERSION 3.22)
project(icons CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

# `ICONS` names a directory of .svg files. Every one is compiled and put in a
# table by its path relative to the .dil that asks -- "icons/add.svg" -- which is
# how an Image finds a name that is only worked out while the app runs, as
# "icons/{modelData}.svg" is in icons.dil. An Image whose source is written out
# in full needs none of this: dilc reads the file where it finds it.
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/icons.dil
    ICONS   ${CMAKE_CURRENT_SOURCE_DIR}/icons)
