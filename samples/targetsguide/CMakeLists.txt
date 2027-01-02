#
# targetsguide -- the example app of docs/TARGETS.md: a notes exporter that
# keeps a note, saves it where the person chooses, shares it, takes text
# shared to it, notifies, keeps a token sealed by the platform, and opens the
# files the system hands it. Every section of the guide is a piece of this.
#
#     .\build.ps1 samples\targetsguide                     # out\targetsguide.apk
#     .\build.ps1 samples\targetsguide -Platform windows   # out\targetsguide-win64\
#     .\tools\preview.ps1 -Project samples\targetsguide
#     ./build.sh --platform linux samples/targetsguide
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(targetsguide VERSION 1.0.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    # the system's share UI: opt-in on Windows (dil/cmake/dil_windows_optin.cmake).
    SHARE
    SOURCES  main.cpp
             exporter.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/targetsguide.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    # Android: dil.DilFileProvider (share_file hands files out as content://)
    # and dil.DilResultActivity (FileDialog, the pickers). The provider is merged
    # into the manifest by build.ps1; the activity is declared in ours.
    FILE_PROVIDER
    RESULT_ACTIVITY
    # dil::notify: the receivers, the tap trampoline, POST_NOTIFICATIONS.
    NOTIFICATIONS
    # What other apps hand this one: a custom scheme, and text from a share sheet.
    LINKS    notesx:
    SHARE_IN text/plain)
