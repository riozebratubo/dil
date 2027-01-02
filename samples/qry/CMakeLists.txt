#
# Queries -- an app whose SQL is declared, checked when it is built.
#
#     .\build.ps1 samples\qry            # -> out\qry.apk
#     .\build.ps1 samples\qry -Install
#     .\tools\preview.ps1 -Project samples\qry    # the same screen on the desktop
#
# QUERIES is what makes it this app: dilc reads notes.qry, checks every
# statement against the schema it declares, and writes the C++ (and the `Query`
# element's table). It implies SQL, so SQLite is built and linked; an app that
# names no .qry links none of the query runtime.
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(qry CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# qry_app.cpp opens the database. The preview builds no app code of its own, so
# the same file is handed to it as a harness.
dil_app(
    SOURCES         main.cpp
                    qry_app.cpp
    DIL             ${CMAKE_CURRENT_SOURCE_DIR}/qry.dil
    QUERIES         ${CMAKE_CURRENT_SOURCE_DIR}/notes.qry
    INCLUDES        ${CMAKE_CURRENT_SOURCE_DIR}
    PREVIEW_HARNESS ${CMAKE_CURRENT_SOURCE_DIR}/qry_app.cpp)

# qry_app.cpp includes the generated notes.qry.h, which a custom command writes.
# Saying so keeps a clean build from compiling it before the header exists.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/qry_app.cpp PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/notes.qry.h")
