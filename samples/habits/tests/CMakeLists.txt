#
# Habits' tests, on DIL Test: the day arithmetic (src/days.cpp) in plain C++,
# and the row component (ui/habit_row.dil) driven headless from a TestCase.
#
#   cmake -S samples/habits/tests -B build/dt-habits
#   cmake --build build/dt-habits --config Release
#   ctest --test-dir build/dt-habits -C Release -L dil
#
# or, with every other suite in the repository: .\tests\dil-test.ps1 -Filter habits
#
cmake_minimum_required(VERSION 3.22)
project(habits_tests CXX C)

get_filename_component(HABITS_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
# DIL's checkout (find-dil.cmake, looked for upwards so that the app can be moved; the checkout
# only: a suite builds against its working tree)
set(FIND_DIL_NO_USE ON)
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../.. ../../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
set(REPO "${DIL_ROOT}")

include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

# One program: a screen under test links DIL's real runtime, which the day
# arithmetic needs anyway (dil::date_now()).
dil_add_test(habits_tests
    ACCESSIBILITY
    SOURCES  tst_days.cpp
             tst_habit_row.cpp
             ${HABITS_DIR}/src/days.cpp
    INCLUDES ${HABITS_DIR}
    DIL      ${HABITS_DIR}/ui/habit_row.dil
             ${CMAKE_CURRENT_LIST_DIR}/habit_row.test.dil)
