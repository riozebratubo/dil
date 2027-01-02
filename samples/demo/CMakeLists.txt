#
# The DIL demo.
#
# An app project like any other: it imports DIL and uses it as a framework. What
# makes it bigger than samples/blank is that it has C++ of its own -- an address
# book its models page shows, an image provider, and a frame counter the screen
# binds to -- so it is also the worked example of an app with a native side.
#
#     .\build.ps1                      # -> out\demo.apk  (this is the default)
#     .\build.ps1 -Install
#     .\tools\preview.ps1              # the same screens on the desktop
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(demo CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# ASSETS: images/ holds the demo's pictures. The two the screen names with a
# literal are read and embedded by dilc, which lists them for packing on its
# own; naming the directory is what puts the other two in the APK, since their
# source is built from a property and no compiler can see it.
#
# INCLUDES is for the preview: the screen's `native { #include "app_state.h" }`
# names app code, and what that header declares is defined for the preview by
# main_screen.preview.cpp, which is picked up because it sits beside the .dil.
dil_app(
    SOURCES  main.cpp
             demo.cpp
             contacts.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/main_screen.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/stat_card.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/note_card.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/controls_gallery.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/platform_page.dil
    NAMESPACE ui
    ASSETS    ${CMAKE_CURRENT_SOURCE_DIR}/images
    INCLUDES  ${CMAKE_CURRENT_SOURCE_DIR})
