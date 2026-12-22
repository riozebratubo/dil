# ImageFormats: every picture format DIL reads, side by side -- and the three
# that are opt-in, asked for here.
#
#     .\build.ps1 samples\imageformats -Install
#     .\build.ps1 samples\imageformats -Platform windows -Run
#
# IMAGE_AVIF builds dav1d, which is C: the project enables C, as every sample
# does.
cmake_minimum_required(VERSION 3.22)
project(imageformats CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/imageformats.dil
    IMAGE_WEBP IMAGE_AVIF IMAGE_HEIC)
