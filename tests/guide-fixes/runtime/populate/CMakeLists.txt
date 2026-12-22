# Populate-opacity probe (fixes 2026-10-19, runtime item 1).
#   .\tests\dil-test.ps1 -Suites tests\guide-fixes\runtime\populate
cmake_minimum_required(VERSION 3.22)
project(populate_probe CXX C)

get_filename_component(HERE "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(REPO "${HERE}/../../../.." ABSOLUTE)

include("${REPO}/dil/CMakeLists.txt")

dil_add_test(populate_probe
    SOURCES  populate_test.cpp
    DIL      "${HERE}/populate.dil")

# The guide's own screen, step 5.
set(APP "${REPO}/samples/animationguide")
dil_add_test(populate_guide
    SOURCES  guide_test.cpp
    DIL      "${APP}/animation_guide.dil" "${APP}/fade_card.dil" "${APP}/spring_card.dil"
             "${APP}/swipe_card.dil" "${APP}/page_flow.dil" "${APP}/list_motion.dil")
target_compile_definitions(populate_guide PRIVATE SHOT_OUT="${CMAKE_BINARY_DIR}/headless_f3.ppm"
                                                  SHOT_OUT_SHELL="${CMAKE_BINARY_DIR}/headless_shell_f3.ppm")
