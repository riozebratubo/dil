#
# Calculator -- simple and scientific, and a showcase of DIL's motion: springs,
# staggered fly-ins, odometer digits, ripples, a neighbour wave, a shader
# background, confetti, and a history tape and settings sheet on springs.
# The expression engine is C++ (calc_engine.h).
#
#     .\build.ps1 samples\calculator -Install
#     .\build.ps1 samples\calculator -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\calculator
#     .\tests\apps-calculator\engine-test.ps1           # the engine on its own
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(calculatorsample VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/calculator.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/calc_key.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/roll_glyph.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/aurora.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/confetti.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/neon_switch.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/history_row.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/neon_slider.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/fonts.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    LOCALES  de es fr it pt nl pl ru sv tr)
