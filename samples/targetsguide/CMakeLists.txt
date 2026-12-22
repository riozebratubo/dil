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
project(targetsguide VERSION 1.0.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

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
