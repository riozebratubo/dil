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
# DIL's checkout (find-dil.cmake, looked for upwards so that the app can be moved; the checkout
# only: a suite builds against its working tree)
set(FIND_DIL_NO_USE ON)
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../.. ../../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
set(REPO "${DIL_ROOT}")

include("${REPO}/dil/CMakeLists.txt")

dil_add_test(animation_test
    SOURCES  animation_test.cpp
    DIL      "${APP}/fade_card.dil"
             "${APP}/spring_card.dil"
             "${APP}/swipe_card.dil"
             "${APP}/page_flow.dil")
