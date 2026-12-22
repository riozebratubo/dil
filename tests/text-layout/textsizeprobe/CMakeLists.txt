# What collation and normalization cost, measured.
# i18n-size-variants.ps1 rewrites probe.dil and the last line below per variant.
cmake_minimum_required(VERSION 3.22)
project(textsize VERSION 0.1.0 LANGUAGES CXX C)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/CMakeLists.txt)
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/probe.dil
    )
