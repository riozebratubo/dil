#
# Demo App, converted from Qt/QML to DIL by qt2dil (see CONVERSION.md).
#
#     .\build.ps1 -Project <this directory> -Install
#     .\tools\preview.ps1 -Project <this directory>
#
cmake_minimum_required(VERSION 3.22)
project(demo VERSION 1.2.3 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../../dil/CMakeLists.txt)

dil_app(
    SOURCES
        main.cpp
    STYLE     material2
    DIL       ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil
    NAMESPACE ui
    INCLUDES  ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src
    # QML writes its colours alpha first ("#FF607D8B").
    COLORS    argb
)

# dil_app()'s INCLUDES reach only the preview harness; the app's own target needs
# them too.
target_include_directories(main PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src)
