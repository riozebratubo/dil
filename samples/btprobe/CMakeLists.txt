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
project(btprobe CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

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
