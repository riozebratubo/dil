# What dil::audio costs, measured. size-variants.ps1 rewrites
# probe.dil and the AUDIO line below for each variant and builds this.
cmake_minimum_required(VERSION 3.22)
project(audiosize VERSION 0.1.0 LANGUAGES CXX C)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/CMakeLists.txt)
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/probe.dil
    )
