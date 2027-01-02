#
# Controls Gallery -- the screens docs/dil_controls/ takes its pictures of.
#
# One component per page of the guide (gallery.dil), each a whole screen, so
# the preview shoots any of them by name. Every DIL style is a variant of this
# one project:
#
#     .\build.ps1 samples\controlsgallery -Variant material
#     .\tools\preview.ps1 -Project samples\controlsgallery -Variant material GalleryButtons --shot b.bmp
#     .\tools\docs-guides\dil-controls\shoot.ps1        # every page, every style
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(controlsgallery VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

set(DIL_APP_VARIANTS ${DIL_STYLES})

if(DIL_APP_VARIANT)
    set(GALLERY_STYLE ${DIL_APP_VARIANT})
else()
    set(GALLERY_STYLE ${DIL_DEFAULT_STYLE})
endif()
message(STATUS "controlsgallery: STYLE ${GALLERY_STYLE}")

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/gallery.dil
    STYLE    ${GALLERY_STYLE}
    # Button and ToolButton icons are names the control works out while
    # running, so the .svg files are compiled into the table here.
    ICONS    ${CMAKE_CURRENT_SOURCE_DIR}/icons)
