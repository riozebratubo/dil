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
project(linkssample VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/links_sample.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    LINKS    dillinks: https://example.com/links
    # A link opens a page: Nav.open(url) against links.nav.
    ROUTES   ${CMAKE_CURRENT_SOURCE_DIR}/links.nav
    SHARE_IN text/plain image/* */*)
