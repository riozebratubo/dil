# Splitter: the app docs/TESTING.md writes tests for. The tests are a CMake
# project of their own, in tests/ (desktop only, never part of the APK).
#
#   .\build.ps1 samples\testingguide                 # the app
#   .\tools\preview.ps1 -Project samples\testingguide         # the preview
#   .\tests\dil-test.ps1 -Suites samples\testingguide\tests   # the tests
#
cmake_minimum_required(VERSION 3.22)
project(testingguide CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    # the system's share UI: opt-in on Windows (dil/cmake/dil_windows_optin.cmake).
    SHARE
    SOURCES         main.cpp
                    src/split.cpp
                    src/app_state.cpp
    DIL             ${CMAKE_CURRENT_SOURCE_DIR}/splitter.dil
    QUERIES         ${CMAKE_CURRENT_SOURCE_DIR}/bills.qry
    INCLUDES        ${CMAKE_CURRENT_SOURCE_DIR}/src
    PREVIEW_HARNESS ${CMAKE_CURRENT_SOURCE_DIR}/src/split.cpp
                    ${CMAKE_CURRENT_SOURCE_DIR}/src/app_state.cpp)

set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/app_state.cpp PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/bills.qry.h")
