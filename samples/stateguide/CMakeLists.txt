#
# State guide -- the compiled examples of docs/STATE_AND_DATA_FLOW.md.
#
# One small "pantry" app, a page per recipe: where state lives, forms with
# validation and dirty tracking, two-way bindings, lists and C++ models,
# master/detail, loading states over a .req, optimistic updates, undo/redo,
# persist and Settings, watchers and Connections, threads.
#
#     .\build.ps1 samples\stateguide                       # -> out\stateguide.apk
#     .\tools\preview.ps1 -Project samples\stateguide               # the same app on the desktop
#     .\tools\preview.ps1 -Project samples\stateguide -BuildOnly    # what the guide's examples are checked with
#
cmake_minimum_required(VERSION 3.22)
project(stateguide CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

set(_sg_cpp src/pantry.cpp)
set(_sg_cpp_abs ${_sg_cpp})
list(TRANSFORM _sg_cpp_abs PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

dil_app(
    SOURCES   main.cpp ${_sg_cpp}
    DIL       ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/globals.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/common.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/where_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/form_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/presets_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/twoway_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/lists_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/detail_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/loading_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/undo_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/settings_page.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/watch_page.dil
    ROUTES    ${CMAKE_CURRENT_SOURCE_DIR}/ui/stateguide.nav
    REQUESTS  ${CMAKE_CURRENT_SOURCE_DIR}/stateguide.req
    NAMESPACE ui
    INCLUDES  ${CMAKE_CURRENT_SOURCE_DIR}
    PREVIEW_HARNESS ${_sg_cpp_abs})
