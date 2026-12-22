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
project(animationguide CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/animation_guide.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/fade_card.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/spring_card.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/swipe_card.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/page_flow.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/list_motion.dil)
