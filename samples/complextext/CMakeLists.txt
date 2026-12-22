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
project(complextext CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/complextext.dil
    TEXT    bidi shaping emoji
    LOCALES de fr ar-EG hi fa ja
    HYPHENATION en de)
