#
# Notify/Work probe -- a sample, and the device check for it.
#
# Notifications now and scheduled, the tap coming back, Android's own toast,
# background tasks the system runs with the app closed, both kinds of download,
# and -- when a google-services.json sits beside this file -- FCM push.
#
#     .\build.ps1 samples\notifywork -Install
#     .\build.ps1 samples\notifywork -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\notifywork    # the screen; nothing is scheduled there
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(notifywork VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# Push only when the Firebase project's file is here: it is per developer and
# is not checked in.
set(_push "")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/google-services.json")
    set(_push PUSH PUSH_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/google-services.json")
endif()

dil_app(
    SOURCES  main.cpp
             tasks.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/notifywork.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    NOTIFICATIONS
    BACKGROUND_WORK
    DOWNLOADS
    ${_push})
