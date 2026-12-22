cmake_minimum_required(VERSION 3.22)
project(flowprobe CXX C)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../../dil/CMakeLists.txt)
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/flowprobe.dil
    LINT)
