#
# Habits -- the app docs/CREATING_AN_APP.md builds, step 8: tests (tests/).
#
#     .\build.ps1 samples\habits              # -> out\habits.apk
#     .\tools\preview.ps1 -Project samples\habits      # the same app on the desktop
#
cmake_minimum_required(VERSION 3.22)
project(habits CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

set(_habits_cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/days.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/habit_store.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/bridge.cpp)

# QUERIES: dilc checks src/habits.qry against its own schema and writes
# gen/habits.qry.h and .cpp; it implies SQL, so SQLite is built and linked.
dil_app(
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
    INCLUDES        ${CMAKE_CURRENT_SOURCE_DIR}
    PREVIEW_HARNESS ${_habits_cpp})

# The store includes the generated habits.qry.h, which a custom command
# writes: saying so keeps a clean build from compiling it before it exists.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/habit_store.cpp PROPERTIES
    OBJECT_DEPENDS "${CMAKE_BINARY_DIR}/gen/habits.qry.h")
