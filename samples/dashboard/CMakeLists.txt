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
project(dashboardsample VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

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
