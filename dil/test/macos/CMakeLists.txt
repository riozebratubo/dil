# dil-test: macos-only (Cocoa, CoreText and Metal: it builds on a Mac; tests\dil-test.ps1 skips it on Windows)
#
# The Mac layer's own suite: the Cocoa view driven with synthesised NSEvents (keys
# through dil_keycodes.h's Ctrl/⌘ rule, the mouse, precise scrolling, the input method), CoreText's fallback fonts,
# the pasteboard, the Keychain, the system's look and the accessibility roles. Needs a Mac with a window server; a
# window is made and never shown.
#
#   cmake -S dil/test/macos -B build/dt-dil-test-macos -G Ninja && cmake --build build/dt-dil-test-macos
#   (cd build/dt-dil-test-macos && ctest -L dil --output-on-failure)
#
cmake_minimum_required(VERSION 3.22)
project(dil_test_macos CXX C)
set(DIL_PLATFORM macos CACHE INTERNAL "")
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(macos_test
    SOURCES macos_test.mm
    ACCESSIBILITY
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/macos_probe.dil
    DEFINES DIL_MACOS=1 DIL_MACOS_DESKTOP=1 DIL_GPU_DISPATCH DIL_HAVE_METAL
    LABELS  macos)
target_compile_options(macos_test PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(macos_test PRIVATE ${DIL_MACOS_FRAMEWORKS})
