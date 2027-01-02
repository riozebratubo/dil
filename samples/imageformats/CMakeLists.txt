# ImageFormats: every picture format DIL reads, side by side -- and the three
# that are opt-in, asked for here.
#
#     .\build.ps1 samples\imageformats -Install
#     .\build.ps1 samples\imageformats -Platform windows -Run
#
# IMAGE_AVIF builds dav1d, which is C: the project enables C, as every sample
# does.
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(imageformats CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/imageformats.dil
    IMAGE_WEBP IMAGE_AVIF IMAGE_HEIC)
