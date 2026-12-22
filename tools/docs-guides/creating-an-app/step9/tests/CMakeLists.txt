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
get_filename_component(REPO "${HABITS_DIR}/../../../.." ABSOLUTE)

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
