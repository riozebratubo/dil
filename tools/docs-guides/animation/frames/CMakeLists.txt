# Frame capture for docs/ANIMATION.md's swipe strip: drives samples/animationguide's
# SwipeCard on DIL Test's virtual clock and writes chosen frames as PPM files,
# which ../strip_from_frames.py lays out as a PNG. Used where the preview's
# scripted gestures cannot be pinned to a frame (see the guide's testing section).
#
#   cmake -S tools/docs-guides/animation/frames -B build/animation-frames -A x64
#   cmake --build build/animation-frames --config Release
#   ctest --test-dir build/animation-frames -C Release -L dil --output-on-failure
#
# or: .\tests\dil-test.ps1 -Suites tools\docs-guides\animation\frames
#
cmake_minimum_required(VERSION 3.22)
project(animation_frames CXX C)

get_filename_component(HERE "${CMAKE_CURRENT_LIST_DIR}" ABSOLUTE)
get_filename_component(REPO "${HERE}/../../../.." ABSOLUTE)
set(APP "${REPO}/samples/animationguide")

include("${REPO}/dil/CMakeLists.txt")

dil_add_test(animation_frames
    SOURCES  capture_frames.cpp
    DIL      "${APP}/swipe_card.dil")
target_compile_definitions(animation_frames PRIVATE
    FRAMES_OUT="${HERE}/out"
    FONT_PATH="${REPO}/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf")
