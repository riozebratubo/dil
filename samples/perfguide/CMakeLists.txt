#
# Perf guide -- the sample behind docs/PERFORMANCE.md.
#
# One list screen written five ways, from slow to fast. `step` picks which one
# the Loader holds, so each can be measured on its own:
#
#     .\build.ps1 samples\perfguide
#     .\tools\preview.ps1 -Project samples\perfguide --set step=1 --dump-inspect step1.txt
#     .\tools\preview.ps1 -Project samples\perfguide --set step=4
#
cmake_minimum_required(VERSION 3.22)
project(perfguide CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
             src/work.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/perfguide.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    # The preview gets the app's C++ too, and a frame timer of its own
    # (src/frame_stats.cpp) that prints what the frames cost on exit.
    PREVIEW_HARNESS ${CMAKE_CURRENT_SOURCE_DIR}/src/work.cpp
                    ${CMAKE_CURRENT_SOURCE_DIR}/src/frame_stats.cpp)
