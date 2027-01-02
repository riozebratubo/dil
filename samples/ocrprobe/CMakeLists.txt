#
# OCR probe -- D92 stage 4's device check for dil::ocr on every platform: Tesseract
# reads a bundled picture of one line of text (pictures/line.png, made by
# tools/ocr/make_probe_picture.py) and the screen shows what it read.
#
#     .\build.ps1 samples\ocrprobe -Install
#     .\build.ps1 samples\ocrprobe -Platform windows -Run
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(ocrprobe VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/ocrprobe.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    ASSETS   ${CMAKE_CURRENT_SOURCE_DIR}/pictures
    OCR)
