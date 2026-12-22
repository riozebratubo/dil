#
# Calculator Theme -- samples/calculator's calculator (the same C++ engine,
# expression entry, simple and scientific keys, memory, history, text size)
# built from the stock DIL controls with no animation of its own, so it takes
# whatever DIL style it is built with.
#
# Every DIL style is a variant of this one project. Without -Variant it builds
# in the default style; -Variant <style> picks one, and -Variant all builds
# each in turn, side by side (out\calculatortheme-<style>.apk, one installed
# app per style):
#
#     .\build.ps1 samples\calculatortheme -Variant all
#     .\build.ps1 samples\calculatortheme -Variant fluent -Install
#     .\build.ps1 samples\calculatortheme -Variant cupertino -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\calculatortheme -Variant materialyou
#
cmake_minimum_required(VERSION 3.22)
project(calculatortheme VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

# The variants: every style DIL ships (material simple material2 fluent
# cupertino materialyou). build.ps1 -Variant all reads this line; name fewer
# to build fewer.
set(DIL_APP_VARIANTS ${DIL_STYLES})

if(DIL_APP_VARIANT)
    set(CALC_STYLE ${DIL_APP_VARIANT})
else()
    set(CALC_STYLE ${DIL_DEFAULT_STYLE})
endif()
message(STATUS "calculatortheme: STYLE ${CALC_STYLE}")

dil_app(
    # Opt-in accessibility (dil/cmake/dil_a11y.cmake): TalkBack, Narrator and
    # VoiceOver read the screen; this app writes Accessible.* of its own.
    ACCESSIBILITY
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/calculatortheme.dil
    STYLE    ${CALC_STYLE}
    # The tool bar's two icons: a ToolButton's icon is a name the button works
    # out while running, so the .svg files are compiled into the table here.
    ICONS    ${CMAKE_CURRENT_SOURCE_DIR}/icons
    # The engine is samples/calculator's (calc_engine.h).
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/../calculator
    LOCALES  de es fr it pt nl pl ru sv tr)
