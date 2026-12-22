#
# keepalivetest -- the app dil/keepalive/test/keepalive-device-test.ps1 builds,
# installs and watches: dil::keepalive started on launch, watching MediaStore's
# pictures, with a task that only logs; and what the background helpers answer.
#
#     .\build.ps1 -Project dil\keepalive\test\keepalivetest -Debug -Install
#
cmake_minimum_required(VERSION 3.22)
project(keepalivetest CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../../CMakeLists.txt)

dil_app(
    BACKGROUND_WORK
    KEEP_ALIVE
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/kat.dil)
