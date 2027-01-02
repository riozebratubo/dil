#
# BT probe -- the dil::bt sample, and the device check for it.
#
# BLE: scan, connect, list a device's characteristics, read / write / subscribe.
# Classic: paired devices and discovery, an RFCOMM (serial port) link, send and
# receive. And both ways of asking for runtime permissions: dil::bt's own
# request_access() and the .dil builtin Platform.requestPermission().
#
#     .\build.ps1 samples\btprobe            # -> out\btprobe.apk
#     .\build.ps1 samples\btprobe -Install
#     .\tools\preview.ps1 -Project samples\btprobe    # the screen only: no Bluetooth off the phone
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(btprobe CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# btprobe_rows.cpp names the generated row type, so it is its own translation
# unit (see the note at its top); the preview compiles it through
# btprobe.preview.cpp instead.
dil_app(
    SOURCES  main.cpp
             btprobe_rows.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/btprobe.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    # dil::bt's Android Java (dil/cmake/dil_bt_toast.cmake).
    BLUETOOTH)
