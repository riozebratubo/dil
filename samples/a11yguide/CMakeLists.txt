#
# A11yguide -- the worked example of docs/ACCESSIBILITY.md: one music player,
# step by step from invisible to accessible.
#
#     .\build.ps1 samples\a11yguide -Install
#     .\tools\preview.ps1 -Project samples\a11yguide
#     .\tools\preview.ps1 -Project samples\a11yguide --set step=4
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(a11yguide CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    # Opt-in accessibility (dil/cmake/dil_a11y.cmake): without this word dilc
    # drops every Accessible.* -- the controls' own too -- and no screen
    # reader bridge is compiled in.
    ACCESSIBILITY
    # Lint the app's own files as they are compiled; the a11y rules
    # (a11y-no-name, font-size-dp) are what step 1 trips over.
    LINT
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/a11yguide.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/step1_bare.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/step2_named.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/step3_grouped.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/step4_keyboard.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/step5_sizes.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/step6_colour.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/step7_controls.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/player_button.dil
            ${CMAKE_CURRENT_SOURCE_DIR}/volume_bar.dil
    ICONS   ${CMAKE_CURRENT_SOURCE_DIR}/icons)
