#
# Habits -- the app docs/CREATING_AN_APP.md builds, step 1: one screen.
#
#     .\build.ps1 samples\habits              # -> out\habits.apk
#     .\tools\preview.ps1 -Project samples\habits      # the same app on the desktop
#
cmake_minimum_required(VERSION 3.22)
project(habits CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/ui/habits.dil)
