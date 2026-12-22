#
# menuprobe -- a MenuBar for the Mac's native menu bar: the bar is not drawn in the
# window; its menus appear between Edit and Window and picking an item triggers it.
#
#     ./build.sh --platform macos --project tools/macos/menuprobe --mac-arch x86_64
#
cmake_minimum_required(VERSION 3.22)
project(menuprobe CXX C)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/CMakeLists.txt)
dil_app(
    SOURCES main.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/menuprobe.dil)
