#
# Habits -- the app docs/CREATING_AN_APP.md builds, step 3: a C++ store.
#
#     .\build.ps1 samples\habits              # -> out\habits.apk
#     .\tools\preview.ps1 -Project samples\habits      # the same app on the desktop
#
cmake_minimum_required(VERSION 3.22)
project(habits CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

# The app's own C++, once for the app and once for the preview, which builds
# no app code of its own unless it is told to (PREVIEW_HARNESS).
set(_habits_cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/habit_store.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/bridge.cpp)

dil_app(
    ACCESSIBILITY
    SOURCES         main.cpp ${_habits_cpp}
    DIL             ${CMAKE_CURRENT_SOURCE_DIR}/ui/habits.dil
                    ${CMAKE_CURRENT_SOURCE_DIR}/ui/globals.dil
                    ${CMAKE_CURRENT_SOURCE_DIR}/ui/habit_row.dil
    INCLUDES        ${CMAKE_CURRENT_SOURCE_DIR}
    PREVIEW_HARNESS ${_habits_cpp})
