#
# OCR probe -- D92 stage 4's device check for dil::ocr on every platform: Tesseract
# reads a bundled picture of one line of text (pictures/line.png, made by
# tools/ocr/make_probe_picture.py) and the screen shows what it read.
#
#     .\build.ps1 samples\ocrprobe -Install
#     .\build.ps1 samples\ocrprobe -Platform windows -Run
#
cmake_minimum_required(VERSION 3.22)
project(ocrprobe VERSION 0.1.0 LANGUAGES CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil/CMakeLists.txt)

dil_app(
    SOURCES  main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/ocrprobe.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}
    ASSETS   ${CMAKE_CURRENT_SOURCE_DIR}/pictures
    OCR)
