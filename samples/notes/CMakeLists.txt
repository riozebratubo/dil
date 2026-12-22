#
# Notes -- a DIL sample written entirely in DIL.
#
#     .\build.ps1 samples\notes            # -> out\notes.apk
#     .\build.ps1 samples\notes -Install
#     .\tools\preview.ps1 -Project samples\notes
#
cmake_minimum_required(VERSION 3.22)
project(notes CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    # Opt-in accessibility (dil/cmake/dil_a11y.cmake): TalkBack, Narrator and
    # VoiceOver read the screen; this app writes Accessible.* of its own.
    ACCESSIBILITY
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/notes.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/note_row.dil)
