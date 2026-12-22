#
# reqapp -- the smallest app that declares a request.
#
# Not a sample: a build check. It exists so that `REQUESTS` in
# dil_app(), dil_add_requests(), the .req codegen and the two .req
# translation units in dil_support are all exercised by a real cross-compile
# and a real link, rather than only by the host-side unit test.
#
# samples/api, in stage 5, is the worked example a person would read.
#
#     .\tests\net-req\req-app-build.ps1
#     .\build.ps1 -Project tests\net-req\reqapp
#     .\tools\preview.ps1 -Project tests\net-req\reqapp
#
cmake_minimum_required(VERSION 3.22)
project(reqapp CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/reqapp.dil
    REQUESTS ${CMAKE_CURRENT_SOURCE_DIR}/api.req
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})

# main.cpp includes the generated api.req.h, which a custom command writes.
# Saying so keeps a clean build from compiling it before the header exists --
# the same thing dil_app() does for dil/app/dil_app.cpp.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/main.cpp PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/api.req.h")
