#
# Controls Gallery -- the screens docs/dil_controls/ takes its pictures of.
#
# One component per page of the guide (gallery.dil), each a whole screen, so
# the preview shoots any of them by name. Every DIL style is a variant of this
# one project, as samples/calculatortheme is:
#
#     .\build.ps1 samples\controlsgallery -Variant material
#     .\tools\preview.ps1 -Project samples\controlsgallery -Variant material GalleryButtons --shot b.bmp
#     .\tools\docs-guides\dil-controls\shoot.ps1        # every page, every style
#
cmake_minimum_required(VERSION 3.22)
project(controlsgallery VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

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
