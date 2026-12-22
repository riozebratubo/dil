#
# qryapp -- the smallest app that declares queries.
#
# Not a sample: a build check. It exists so that `QUERIES` in dil_app(),
# dil_add_queries(), the .qry codegen (dilc's own SQLite included) and the
# dil::sql::qry runtime are all exercised by a real cross-compile and a real
# link, and by a real run on a phone, rather than only by the host-side unit
# test.
#
#     .\tests\qry-core\qry-app-build.ps1
#     .\build.ps1 -Project tests\qry-core\qryapp
#     .\tools\preview.ps1 -Project tests\qry-core\qryapp
#
cmake_minimum_required(VERSION 3.22)
project(qryapp CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/qryapp.dil
    QUERIES  ${CMAKE_CURRENT_SOURCE_DIR}/notes.qry ${CMAKE_CURRENT_SOURCE_DIR}/tags.qry
             ${CMAKE_CURRENT_SOURCE_DIR}/live.qry
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})

# main.cpp includes the generated notes.qry.h, which a custom command writes.
# Saying so keeps a clean build from compiling it before the header exists --
# the same thing dil_app() does for dil/app/dil_app.cpp.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/main.cpp PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/notes.qry.h;${CMAKE_BINARY_DIR}/gen/tags.qry.h;${CMAKE_BINARY_DIR}/gen/live.qry.h")
