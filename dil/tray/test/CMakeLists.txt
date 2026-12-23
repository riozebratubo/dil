# dil::tray on Windows, driven through the hidden window its icon talks to: the
# icon added to the shell and taken away, clicks arriving as their events, the
# native menu choosing by the items' ids, and the icon put back when Explorer
# restarts. No mouse, no balloon. A desktop suite with no DIL; tests\dil-test.ps1
# finds it.
#
#   cmake -S dil/tray/test -B build/tray-test
#   cmake --build build/tray-test --config Release && ctest --test-dir build/tray-test -C Release --output-on-failure
#
cmake_minimum_required(VERSION 3.20)
project(dil_tray_test CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/test/dil_test.cmake")

if(NOT WIN32)
    # Linux's StatusNotifierItem needs a session bus and a watcher, macOS a
    # Cocoa run loop: neither is here yet.
    return()
endif()

add_library(dil_tray_lib STATIC
    "${REPO}/dil/tray/dil_tray.cpp"
    "${REPO}/dil/tray/dil_tray_win32.cpp"
    # dil_tray.cpp sets app_window's close-hides guard (review 2026-11-20c).
    "${REPO}/dil/runtime/dil_app_window.cpp"
    # ...which asks the runtime for the close hooks (ApplicationWindow's close()):
    # this suite's own, since theirs come with the whole Window element.
    "${CMAKE_CURRENT_LIST_DIR}/app_close_hooks.cpp"
    "${REPO}/dil/runtime/dil_jpeg.cpp"
    "${REPO}/dil/runtime/dil_png.cpp"
    "${REPO}/dil/runtime/dil_inflate.cpp")
target_compile_features(dil_tray_lib PUBLIC cxx_std_17)
target_include_directories(dil_tray_lib PUBLIC "${REPO}")
if(MSVC)
    target_compile_options(dil_tray_lib PRIVATE /utf-8 /W3)
    target_compile_definitions(dil_tray_lib PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
endif()

dil_add_test(tray_test SOURCES tray_test.cpp LIBS dil_tray_lib LABELS tray)
