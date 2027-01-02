# The thermostat: DIL on a device with a panel and no window system.
#
#   .\tools\embedded\thermostat-sim.ps1                 the simulator, on the PC
#   cmake -S samples/thermostat -B build/thermostat-fb -DDIL_SOFT=ON -DDIL_BOARD=linuxfb
#                                                       a Linux board's framebuffer
#
# An embedded app is drawn by the software renderer: configure with -DDIL_SOFT=ON.
#
#   .\tools\embedded\thermostat-pico.ps1                the RP2350 firmware (a .uf2)
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})

# A Pico's firmware is built with the Pico SDK, which has to be brought in
# before project(): it names the compiler.
if(DIL_BOARD STREQUAL "pico")
    include($ENV{PICO_SDK_PATH}/external/pico_sdk_import.cmake)
endif()

project(thermostat VERSION 1.0.0 LANGUAGES CXX C ASM)

if(DIL_BOARD STREQUAL "pico")
    pico_sdk_init()
endif()

include(${DIL_DIR}/CMakeLists.txt)

# Glyphs made ahead of time (thermostat-sim.ps1 -Bake writes the file): the
# device draws them from its flash, and its glyph atlas costs it no memory.
set(THERMOSTAT_GLYPHS "" CACHE FILEPATH "what the simulator's --bake-glyphs wrote")

# ...and nothing but them: no font files and no TrueType code in the program.
option(THERMOSTAT_FONT_BAKED "carry baked glyphs only, no fonts" OFF)
set(_baked "")
if(THERMOSTAT_FONT_BAKED)
    set(_baked FONT_BAKED)
endif()

# Pictures as pixels, and no decoder in the program.
option(THERMOSTAT_BAKE_IMAGES "carry pictures as pixels, no decoders" OFF)
if(THERMOSTAT_BAKE_IMAGES)
    list(APPEND _baked BAKE_IMAGES)
endif()

dil_embedded_app(thermostat
    SOURCES main.cpp
    ${_baked}
    GLYPHS  "${THERMOSTAT_GLYPHS}"
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/thermostat.dil
    APP_ID  org.dil.thermostat
    FONT_SUBSET            # every character it shows is written in thermostat.dil
    BOARD   sim)
