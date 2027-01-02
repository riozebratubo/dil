#
# Custom Style Guide -- the sample behind docs/CUSTOM_CONTROLS_AND_STYLES.md:
# a component of the app's own (TagChip), customised shipped controls, the
# Theme and the app's own tokens, and a mini-style of the app's own.
#
# Every DIL style is a variant, plus `brand`: the simple style with some of its
# art replaced by the app's (ui/brand/):
#
#     .\tools\preview.ps1 -Project samples\customstyleguide                  # material
#     .\tools\preview.ps1 -Project samples\customstyleguide -Variant fluent
#     .\build.ps1 samples\customstyleguide -Variant brand -Platform windows
#     .\build.ps1 samples\customstyleguide -Variant all
#     .\tools\preview.ps1 -Project samples\customstyleguide -Variant brand
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(customstyleguide VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

set(DIL_APP_VARIANTS ${DIL_STYLES} brand)

set(_ui ${CMAKE_CURRENT_SOURCE_DIR}/ui)
set(_dil
    ${_ui}/main.dil
    ${_ui}/brand.dil
    ${_ui}/tag_chip.dil
    ${_ui}/buttons.dil
    ${_ui}/theme_page.dil
    ${_ui}/controls_page.dil)

if(DIL_APP_VARIANT STREQUAL "brand")
    # The app's mini-style: the simple style, with the parts below drawn by
    # the app. A file here declares a component the style ships (StateLayer,
    # ButtonBackground, ...), so the shipped one is left out of the build.
    set(_style simple)
    list(APPEND _dil
        ${_ui}/brand/state_layer.dil
        ${_ui}/brand/button_background.dil
        ${_ui}/brand/switch_indicator.dil
        ${_ui}/brand/check_indicator.dil)
elseif(DIL_APP_VARIANT)
    set(_style ${DIL_APP_VARIANT})
else()
    set(_style ${DIL_DEFAULT_STYLE})
endif()
message(STATUS "customstyleguide: STYLE ${_style} (variant '${DIL_APP_VARIANT}')")

dil_app(
    ACCESSIBILITY
    SOURCES main.cpp
    DIL     ${_dil}
    STYLE   ${_style}
    ICONS   ${_ui}/icons)
