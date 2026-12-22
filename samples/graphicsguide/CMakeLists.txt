#
# DIL Graphics Guide -- the examples of docs/GRAPHICS.md, one step per page:
# a small chart that grows from rectangles to a path, to a Canvas, to C++,
# and then gets layers, a shader and a turn in perspective.
#
#     .\build.ps1 samples\graphicsguide                       # -> out\graphicsguide.apk
#     .\tools\preview.ps1 -Project samples\graphicsguide --set step=4  # one page on the desktop
#
cmake_minimum_required(VERSION 3.22)
project(graphicsguide CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp ui/chartview.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/ui/guide.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step1_bars.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step2_motion.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step3_line.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step4_handles.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step5_canvas.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/chartview.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step6_painted.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step7_layers.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step8_shader.dil
             ${CMAKE_CURRENT_SOURCE_DIR}/ui/step9_flip.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/ui
    # The preview is built in a tree of its own: the app's C++ by absolute path.
    PREVIEW_HARNESS ${CMAKE_CURRENT_SOURCE_DIR}/ui/chartview.cpp)
