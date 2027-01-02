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
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(reorderprobe CXX C)

# DIL, as a framework: include() rather than add_subdirectory(), because this
# file defines the functions used below.
include(${DIL_DIR}/CMakeLists.txt)

# The app: its C++, and its layouts. The first .dil is the screen -- the one
# main.cpp runs and the one the preview opens first.
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/reorderprobe.dil)
