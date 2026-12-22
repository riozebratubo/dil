#
# multiwin -- the Windows multi-window probe: Window elements as windows of
# their own (keys, pointer, flags, modality, geometry both ways) and popups in
# windows of their own.
#
#     .\build.ps1 samples\multiwin -Platform windows
#     .\tools\preview.ps1 -Project samples\multiwin
#
cmake_minimum_required(VERSION 3.22)
project(multiwin CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/multiwin.dil)
