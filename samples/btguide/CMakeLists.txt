#
# Pulse -- the docs/BLUETOOTH.md sample: a BLE heart-rate monitor on dil::bt.
# Scan, connect, subscribe, read and write; remember the strap, reconnect with
# a back-off, bind to one strap; and a Classic RFCOMM line terminal.
#
#     .\build.ps1 samples\btguide                     # -> out\btguide.apk
#     .\build.ps1 samples\btguide -Install
#     .\build.ps1 samples\btguide -Platform windows   # WinRT BLE (no Classic)
#     .\tools\preview.ps1 -Project samples\btguide Pulse       # with a fake strap (pulse.preview.cpp)
#
# The C++ that does not touch the screen (src/hr_protocol.cpp,
# src/pulse_link.cpp) is also what tests/ runs against dil::bt::fake.
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(btguide CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
             src/hr_protocol.cpp
             src/pulse_link.cpp
             src/device_store.cpp
             src/serial_link.cpp
             src/pulse_bridge.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/pulse.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    # dil::bt's Android Java (dil/cmake/dil_bt_toast.cmake): without it an
    # Android build that names dil::bt fails to link.
    BLUETOOTH)
