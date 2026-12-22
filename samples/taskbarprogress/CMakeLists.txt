#
# TaskbarProgress -- the probe for Dil.taskbarProgress (dil_app TASKBAR_PROGRESS):
# a progress bar on the app's taskbar button (Windows), Dock icon (macOS) or
# launcher icon (Linux: KDE Plasma, Ubuntu Dock, Plank ...).
#
#     .\build.ps1 -Platform windows samples\taskbarprogress
#     ./build.sh --platform linux samples/taskbarprogress
#
cmake_minimum_required(VERSION 3.22)
project(taskbarprogress CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/taskbarprogress.dil
    TASKBAR_PROGRESS)
