# The animation guide's tests (docs/ANIMATION.md, "Testing animations"): each
# step's screen, driven headless on DIL Test's virtual clock, so an animation
# is checked at exact moments rather than by eye.
#
#   cmake -S samples/animationguide/tests -B build/animationguide-tests -A x64
#   cmake --build build/animationguide-tests --config Release
#   ctest --test-dir build/animationguide-tests -C Release -L dil --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(animationguide_tests CXX C)

get_filename_component(APP  "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(REPO "${APP}/../.." ABSOLUTE)

include("${REPO}/dil/CMakeLists.txt")

dil_add_test(animation_test
    SOURCES  animation_test.cpp
    DIL      "${APP}/fade_card.dil"
             "${APP}/spring_card.dil"
             "${APP}/swipe_card.dil"
             "${APP}/page_flow.dil")
