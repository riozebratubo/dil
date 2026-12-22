cmake_minimum_required(VERSION 3.22)
project(kinds CXX C)
# A probe: every kind of DIL code a debugger steps through.
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../../dil/CMakeLists.txt)
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/kinds.dil)
