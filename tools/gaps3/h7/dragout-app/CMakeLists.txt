# drag out on a real desktop -- an Automatic drag carrying
# text and HTML (and, on the second chip, a file) out of the app, back onto a
# DropArea keyed by a MIME type, and onto a Window element's own DropArea.
#
#     .\build.ps1 -Project tools\gaps3\h7\dragout-app -Platform windows
#     tools\gaps3\h7\dragout-run.ps1      # drives it with the real mouse
cmake_minimum_required(VERSION 3.22)
project(dragout CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/dragout.dil)
