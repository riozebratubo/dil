#
# App Skeleton -- what `dil --create --from-skeleton` copies: settings, themes and a database.
#
#     .\build.ps1 samples\appskeleton -Install
#     .\tools\preview.ps1 -Project samples\appskeleton
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(appskeleton CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# The version the settings page shows: APP_VERSION, then "+g" and the short revision of
# the git tree it was built from. Written to a header rather than passed as a definition, so the
# preview's harness -- built in a tree of its own -- reads the same one.
# APP_VERSION is Manifest.json's version, the one the packages carry too.
set(APP_VERSION ${DIL_APP_VERSION})
set(_git_rev "")
execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    OUTPUT_VARIABLE _git_rev
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE)
if(_git_rev)
    set(_git_rev "+g${_git_rev}")
endif()
set(_appgen "${CMAKE_BINARY_DIR}/appgen")
file(WRITE "${_appgen}/app_version.h.tmp"
    "// Written by CMakeLists.txt.\n"
    "#define SKELETON_VERSION_NUMBER \"${APP_VERSION}\"\n"
    "#define SKELETON_VERSION_FULL \"${APP_VERSION}${_git_rev}\"\n")
configure_file("${_appgen}/app_version.h.tmp" "${_appgen}/app_version.h" COPYONLY)

set(_skel_cpp
    src/app_paths.cpp
    src/bridge.cpp
    src/database.cpp
    src/settings.cpp)

# The preview's harness is built in a tree of its own, so it takes the same
# files by absolute path.
set(_skel_cpp_abs)
foreach(_f ${_skel_cpp})
    list(APPEND _skel_cpp_abs ${CMAKE_CURRENT_SOURCE_DIR}/${_f})
endforeach()

dil_app(
    SOURCES
        main.cpp
        ${_skel_cpp}
    STYLE     material2
    DIL       ${CMAKE_CURRENT_SOURCE_DIR}/ui/main.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/globals.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/toast.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/toolbar.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/settings_switch.dil
              ${CMAKE_CURRENT_SOURCE_DIR}/ui/settings_screen.dil
    # The settings page, a route.
    ROUTES    ${CMAKE_CURRENT_SOURCE_DIR}/ui/app.nav
    NAMESPACE ui
    # The settings screen's back arrow: an icon.source is a name the button
    # works out while running, so the .svg is compiled into the table here.
    ICONS     ${CMAKE_CURRENT_SOURCE_DIR}/ui/icons
    # Every statement the app's SQLite file runs (src/database.cpp calls them).
    QUERIES   ${CMAKE_CURRENT_SOURCE_DIR}/src/skeleton.qry
    INCLUDES  ${CMAKE_CURRENT_SOURCE_DIR} ${_appgen}
    # The app font: registered before the
    # first frame under the family the file gives ("Open Sans"), which
    # main.cpp -- through bridge::ensure() -- makes the app font.
    FONTS     ${CMAKE_CURRENT_SOURCE_DIR}/ui/fonts/opensans.ttf
    # The screens write their colours alpha first ("#FF607D8B").
    COLORS    argb
    PREVIEW_HARNESS
        ${_skel_cpp_abs}
    SQL)

# dil_app()'s INCLUDES reach only the preview harness; the app's own
# target needs the version header too.
target_include_directories(main PRIVATE ${_appgen})
