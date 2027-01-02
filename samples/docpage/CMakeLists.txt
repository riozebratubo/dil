#
# DocPage -- D5's verification app: dil::doc and the DocumentPage element,
# paginating a real book chapter (baked into chapter_data.cpp; see README.md).
#
#     .\build.ps1 samples\docpage           # -> out\docpage.apk
#     .\build.ps1 samples\docpage -Install
#     .\tools\preview.ps1 -Project samples\docpage   # the same app on the desktop
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(docpage CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp chapter_data.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/docpage.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})
