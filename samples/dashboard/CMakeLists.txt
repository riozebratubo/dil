#
# Dashboard -- a sample, and the device check
# for layouts from data: Host { source } over bundled documents (layouts/), a
# compiled component a document names (StatTile, opted in with DYNAMIC), store
# keys and a list moved on from C++, named actions the screen hears, and a
# document with mistakes in it.
#
#     .\build.ps1 samples\dashboard -Install
#     .\build.ps1 samples\dashboard -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\dashboard
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(dashboardsample VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    # Opt-in accessibility (dil/cmake/dil_a11y.cmake): TalkBack, Narrator and
    # VoiceOver read the screen; this app writes Accessible.* of its own.
    ACCESSIBILITY
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/dashboard.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/stat_tile.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    ASSETS   ${CMAKE_CURRENT_SOURCE_DIR}/layouts
    DYNAMIC  StatTile Button)
