#
# Habits -- the app docs/CREATING_AN_APP.md builds, step by step.
#
#     .\build.ps1 samples\habits                     # -> out\habits.apk
#     .\build.ps1 samples\habits -Platform windows   # -> out\habits-win64\habits.exe
#     .\tools\preview.ps1 -Project samples\habits             # the same app on the desktop
#     tests\CMakeLists.txt                           # its tests, on DIL Test
#
cmake_minimum_required(VERSION 3.22)
# Which DIL: find-dil.cmake, looked for upwards so that this folder can be moved (BUILD.md,
# "Which DIL builds an app"). Before project(); it sets DIL_DIR, included below.
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(habits VERSION 1.0.0 LANGUAGES CXX C)

include(${DIL_DIR}/CMakeLists.txt)

# ---- the app ---------------------------------------------------------------------

# The app's own C++, once for the app and once for the preview, which builds
# no app code of its own unless it is told to (PREVIEW_HARNESS). The catalogs
# are the app's alone: the preview shows the source text.
set(_habits_cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/days.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/habit_store.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/bridge.cpp)

# ACCESSIBILITY  the rows write Accessible.* for TalkBack, Narrator and VoiceOver
# ROUTES         ui/routes.nav: Nav.habit(id), Nav.settings()
# QUERIES        src/habits.qry, checked against its schema; implies SQL (SQLite)
# REQUESTS       src/quotes.req, the quote of the day; the Request element checks against it
# TRANSLATIONS   each i18n/<lang>.po, a table compiled into the app; a language not listed costs nothing
dil_app(
    # the system's share UI: opt-in on Windows (dil/cmake/dil_windows_optin.cmake).
    SHARE
    ACCESSIBILITY
    SOURCES         main.cpp ${_habits_cpp}
    DIL             ${CMAKE_CURRENT_SOURCE_DIR}/ui/habits.dil
                    ${CMAKE_CURRENT_SOURCE_DIR}/ui/globals.dil
                    ${CMAKE_CURRENT_SOURCE_DIR}/ui/habit_row.dil
                    ${CMAKE_CURRENT_SOURCE_DIR}/ui/habit_page.dil
                    ${CMAKE_CURRENT_SOURCE_DIR}/ui/settings_page.dil
    ROUTES          ${CMAKE_CURRENT_SOURCE_DIR}/ui/routes.nav
    QUERIES         ${CMAKE_CURRENT_SOURCE_DIR}/src/habits.qry
    REQUESTS        ${CMAKE_CURRENT_SOURCE_DIR}/src/quotes.req
    TRANSLATIONS    ${CMAKE_CURRENT_SOURCE_DIR}/i18n/pt_BR.po
    INCLUDES        ${CMAKE_CURRENT_SOURCE_DIR}
    PREVIEW_HARNESS ${_habits_cpp})

# The store includes the generated habits.qry.h, which a custom command
# writes: saying so keeps a clean build from compiling it before it exists.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/habit_store.cpp PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/habits.qry.h")
