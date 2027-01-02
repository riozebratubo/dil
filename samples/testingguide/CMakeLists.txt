# Splitter: the app docs/TESTING.md writes tests for. The tests are a CMake
# project of their own, in tests/ (desktop only, never part of the APK).
#
#   .\build.ps1 samples\testingguide                 # the app
#   .\tools\preview.ps1 -Project samples\testingguide         # the preview
#   .\tests\dil-test.ps1 -Suites samples\testingguide\tests   # the tests
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(testingguide CXX C)

include(${DIL_DIR}/CMakeLists.txt)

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
