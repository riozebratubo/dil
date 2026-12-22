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
project(calculatorsample VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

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
