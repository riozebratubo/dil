#
# Pickprobe -- the device check for DIL's activity-result bridge (F5: the
# document picker, the document creator and the camera) and the FileDialog
# control (F6).
#
#     .\build.ps1 samples\pickprobe          # -> out\pickprobe.apk
#     .\tools\preview.ps1 -Project samples\pickprobe  # the Windows Open/Save dialogs
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(pickprobe CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# FILE_PROVIDER for the camera's output URI; RESULT_ACTIVITY for everything.
dil_app(
    # the system's share UI and the camera capture: opt-in on Windows (dil/cmake/dil_windows_optin.cmake).
    SHARE
    CAMERA
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/pickprobe.dil
    FILE_PROVIDER
    RESULT_ACTIVITY)
