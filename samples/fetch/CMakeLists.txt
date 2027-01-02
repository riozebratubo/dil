#
# Fetch -- the dil::net sample.
#
# An app project like any other; what makes it this one is the INTERNET
# permission in its manifest and the native functions in fetch.dil.
#
#     .\build.ps1 samples\fetch            # -> out\fetch.apk
#     .\build.ps1 samples\fetch -Install
#     .\tools\preview.ps1 -Project samples\fetch    # the same screen on the desktop
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(fetch CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# INCLUDES is for the preview: fetch.dil's `native { #include "fetch_app.h" }`
# names app code, and what that header declares is defined for the preview by
# fetch.preview.cpp, which is picked up because it sits beside the .dil.
dil_app(
    SOURCES  main.cpp
             fetch_json.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/fetch.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})
