#
# Reorderprobe -- the DIL app template.
#
# An app project: it imports DIL and uses it as a framework. Nothing above this
# directory knows the app exists.
#
#     .\build.ps1 samples\reorderprobe            # -> out\reorderprobe.apk
#     .\build.ps1 samples\reorderprobe -Install
#     .\tools\preview.ps1 -Project samples\reorderprobe    # the same app on the desktop
#
# To start an app of your own, copy this directory, rename reorderprobe.dil and the
# component inside it, change the package and the label in AndroidManifest.xml,
# and point the three names below at your files.
#
cmake_minimum_required(VERSION 3.22)
project(reorderprobe CXX C)

# DIL, as a framework: include() rather than add_subdirectory(), because this
# file defines the functions used below.
include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

# The app: its C++, and its layouts. The first .dil is the screen -- the one
# main.cpp runs and the one the preview opens first.
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/reorderprobe.dil)
