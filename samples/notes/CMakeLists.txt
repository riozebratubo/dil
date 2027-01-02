#
# Notes -- a DIL sample written entirely in DIL.
#
#     .\build.ps1 samples\notes            # -> out\notes.apk
#     .\build.ps1 samples\notes -Install
#     .\tools\preview.ps1 -Project samples\notes
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(notes CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    # Opt-in accessibility (dil/cmake/dil_a11y.cmake): TalkBack, Narrator and
    # VoiceOver read the screen; this app writes Accessible.* of its own.
    ACCESSIBILITY
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/notes.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/note_row.dil)
