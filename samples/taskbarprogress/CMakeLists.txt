#
# TaskbarProgress -- the probe for Dil.taskbarProgress (dil_app TASKBAR_PROGRESS):
# a progress bar on the app's taskbar button (Windows), Dock icon (macOS) or
# launcher icon (Linux: KDE Plasma, Ubuntu Dock, Plank ...).
#
#     .\build.ps1 -Platform windows samples\taskbarprogress
#     ./build.sh --platform linux samples/taskbarprogress
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(taskbarprogress CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/taskbarprogress.dil
    TASKBAR_PROGRESS)
