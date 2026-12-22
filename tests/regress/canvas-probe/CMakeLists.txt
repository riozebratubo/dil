#
# canvas-probe -- throwaway app proving F2's Canvas element builds, links and
# draws. Kept per the project's intermediary-artifacts policy.
#
#     .\build.ps1 -Project tests\regress\canvas-probe -Install
#     .\tools\preview.ps1 -Project tests\regress\canvas-probe
#
cmake_minimum_required(VERSION 3.22)
project(canvas_probe CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/CMakeLists.txt)

dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/canvas_probe.dil)
