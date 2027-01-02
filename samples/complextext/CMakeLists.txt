#
# complextext -- the complex-text probe: right-to-left and mixed-direction
# paragraphs, shaped scripts (Arabic, Hebrew, Indic, Thai), colour emoji,
# hyphenation, and locale-aware numbers and dates. Every one of them is opt-in
# (dil/cmake/dil_text.cmake): an app that lists none links none.
#
#     .\build.ps1 samples\complextext -Platform windows
#     .\tools\preview.ps1 -Project samples\complextext
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(complextext CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/complextext.dil
    TEXT    bidi shaping emoji
    LOCALES de fr ar-EG hi fa ja
    HYPHENATION en de)
