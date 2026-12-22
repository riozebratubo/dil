#
# DocPage -- D5's verification app: dil::doc and the DocumentPage element,
# paginating a real book chapter (baked into chapter_data.cpp; see README.md).
#
#     .\build.ps1 samples\docpage           # -> out\docpage.apk
#     .\build.ps1 samples\docpage -Install
#     .\tools\preview.ps1 -Project samples\docpage   # the same app on the desktop
#
cmake_minimum_required(VERSION 3.22)
project(docpage CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp chapter_data.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/docpage.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})
