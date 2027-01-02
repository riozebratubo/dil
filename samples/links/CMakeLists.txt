#
# Links -- a sample, and the device check for inbound
# links, shares and drops: the Inbound element over a custom scheme
# (dillinks:) and a verified link (https://example.com/links, inert until the
# site serves gen/links/*), a share sheet's text and files, and a DropArea
# taking drags from other apps.
#
#     .\build.ps1 samples\links -Install
#     .\build.ps1 samples\links -Platform windows -Run
#     .\tools\preview.ps1 -Project samples\links
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(linkssample VERSION 0.1.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/links_sample.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    LINKS    dillinks: https://example.com/links
    # A link opens a page: Nav.open(url) against links.nav.
    ROUTES   ${CMAKE_CURRENT_SOURCE_DIR}/links.nav
    SHARE_IN text/plain image/* */*)
