#
# Animation guide -- the worked example of docs/ANIMATION.md.
#
# One card, grown a step at a time: it fades in, springs open, is swiped
# away, and opens a page with a choreographed transition. Each step is its
# own file and its own tab, so every stage of the guide compiles as written.
#
#     .\build.ps1 samples\animationguide
#     .\tools\preview.ps1 -Project samples\animationguide
#     .\tools\preview.ps1 -Project samples\animationguide --set step=3
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(animationguide CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/animation_guide.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/fade_card.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/spring_card.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/swipe_card.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/page_flow.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/list_motion.dil)
