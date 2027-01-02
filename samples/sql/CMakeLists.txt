#
# SQL -- an app that keeps its data in SQLite.
#
#     .\build.ps1 samples\sql            # -> out\sql.apk
#     .\build.ps1 samples\sql -Install
#     .\tools\preview.ps1 -Project samples\sql    # the same screen on the desktop
#
# What makes it this app is the SQL keyword below: without it, none of SQLite
# is built or linked, and the amalgamation is not even downloaded.
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(sql CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# sql_app.cpp is the app's database code. The preview builds no app code of its
# own, so the same file is handed to it as a harness -- the screen's native
# blocks name it, and INCLUDES says where its header is.
dil_app(
    SOURCES         main.cpp
                    sql_app.cpp
    DIL             ${CMAKE_CURRENT_SOURCE_DIR}/sql.dil
    INCLUDES        ${CMAKE_CURRENT_SOURCE_DIR}
    PREVIEW_HARNESS ${CMAKE_CURRENT_SOURCE_DIR}/sql_app.cpp
    SQL)
