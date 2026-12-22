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
project(sql CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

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
