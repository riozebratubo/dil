#
# Video probe -- D92 stage 4's device check for dil::video: a bundled clip
# (media/, the same quarters.mp4 rdil-video's tests use: red and green over blue
# and white) played on the GPU where the platform has a route -- MediaCodec on
# Android, VideoToolbox on the Mac -- else on the CPU. The log says which.
#
#     .\build.ps1 samples\videoprobe -Install
#     .\build.ps1 samples\videoprobe -Platform windows -Run
#
cmake_minimum_required(VERSION 3.22)
project(videoprobe VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/videoprobe.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    ASSETS   ${CMAKE_CURRENT_SOURCE_DIR}/media
    AUDIO    VIDEO)
