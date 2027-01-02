#
# multiwin -- the Windows multi-window probe: Window elements as windows of
# their own (keys, pointer, flags, modality, geometry both ways) and popups in
# windows of their own.
#
#     .\build.ps1 samples\multiwin -Platform windows
#     .\tools\preview.ps1 -Project samples\multiwin
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(multiwin CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/multiwin.dil)
