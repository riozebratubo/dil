# dil::Signal (dil/runtime/dil_signal.h, 2026-11-08): Signal-and-slot connect for C++ at near-zero
# cost. tests\dil-test.ps1 finds these through dil_add_test().
#
#   signal_test            the core alone: no DIL, no screen
#   component_signal_test  the signals dilc declares, heard from C++ through <name>_signal():
#                          a component's, a screen's own and a global's (signals_probe.dil)
#   handlers_test          several handlers of one event, a base's and its derived's
#                          (handlers_probe.dil)
#
#   cmake -S tests/runtime-signals -B build/runtime-signals
#   cmake --build build/runtime-signals && ctest --test-dir build/runtime-signals --output-on-failure
#
cmake_minimum_required(VERSION 3.22)
project(dil_runtime_signals CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

add_library(dil_signal_lib STATIC "${REPO}/dil/runtime/dil_signal.cpp")
target_compile_features(dil_signal_lib PUBLIC cxx_std_17)
target_include_directories(dil_signal_lib PUBLIC "${REPO}")
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(dil_signal_lib PUBLIC Threads::Threads)
endif()

dil_add_test(signal_test SOURCES "${CMAKE_CURRENT_LIST_DIR}/signal_test.cpp" LIBS dil_signal_lib LABELS runtime)

dil_add_test(component_signal_test
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/component_signal_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/signals_probe.dil
    LABELS  runtime)

dil_add_test(handlers_test
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/handlers_test.cpp
    DIL     ${CMAKE_CURRENT_LIST_DIR}/handlers_probe.dil
    LABELS  runtime)
