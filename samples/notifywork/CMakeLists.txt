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
project(notifywork VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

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
