#
# Api -- the .req sample: requests declared in a file, sent from a screen.
#
# api.req declares three requests against JSONPlaceholder; api.dil sends them
# with `Request { }` elements and shows what came back in two ListViews. The
# app's only C++ is main.cpp and the row types in api_types.h.
#
#     .\build.ps1 samples\api              # -> out\api.apk
#     .\build.ps1 samples\api -Install
#     .\tools\preview.ps1 -Project samples\api      # the same screen on the desktop
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(api CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# REQUESTS compiles api.req into gen/api.req.h and .cpp, and hands it to dilc
# along with api.dil so the Request elements are checked against it.
dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/api.dil
    REQUESTS ${CMAKE_CURRENT_SOURCE_DIR}/api.req
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})
