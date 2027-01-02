#
# dil - the command-line tool (README.md). A HOST tool, as dilc is: it runs on the build machine and
# ships nothing to an app. update-dil-cli.ps1 / .sh at the repository root build it and put it there.
#
cmake_minimum_required(VERSION 3.16)
project(dil_cli CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(dil_cli dil_cli.cpp)
set_target_properties(dil_cli PROPERTIES OUTPUT_NAME dil)
target_include_directories(dil_cli PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../..")   # "dil/dil_version.h"

if(MSVC)
    # The C++ runtime inside the exe: it runs on a machine without the redistributable.
    target_compile_options(dil_cli PRIVATE /W4 /permissive- /EHsc /utf-8 /MT$<$<CONFIG:Debug>:d>)
    target_compile_definitions(dil_cli PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_link_libraries(dil_cli PRIVATE advapi32 user32)
    # dilc's manifest: a UTF-8 process code page, for paths and titles with any characters in them.
    target_sources(dil_cli PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../compiler/dilc.manifest")
else()
    target_compile_options(dil_cli PRIVATE -Wall -Wextra)
    if(NOT APPLE)
        target_link_options(dil_cli PRIVATE -static-libstdc++ -static-libgcc)
    endif()
endif()
