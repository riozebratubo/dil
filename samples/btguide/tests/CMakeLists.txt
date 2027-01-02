#
# Pulse's suites, on DIL Test, against dil::bt::fake -- a scriptable BLE
# peripheral in the same process. No radio, no screen:
#
#     cmake -S samples\btguide\tests -B build\btguide-tests
#     cmake --build build\btguide-tests --config Debug
#     ctest --test-dir build\btguide-tests -C Debug -L dil --output-on-failure
#
# The fake is a whole dil::bt backend: it is linked *instead of*
# dil_bt_none.cpp / dil_bt_android.cpp, never beside one.
#
cmake_minimum_required(VERSION 3.20)
project(btguide_tests CXX C)

get_filename_component(APP  "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
# DIL's checkout (find-dil.cmake, looked for upwards so that the app can be moved; the checkout
# only: a suite builds against its working tree)
set(FIND_DIL_NO_USE ON)
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../.. ../../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
set(REPO "${DIL_ROOT}")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

include("${REPO}/dil/test/dil_test.cmake")

add_library(btguide_ble STATIC
    "${REPO}/dil/bt/dil_bt.cpp"          # uuid(), power_name()
    "${REPO}/dil/bt/dil_bt_fake.cpp"     # the backend: Scan, Gatt, power() ... over fake::Peripheral
    "${REPO}/dil/bt/dil_bt_link.cpp"     # dil::bt::Link, for the Link cases
    "${REPO}/dil/runtime/dil_after.cpp"  # dil::after / dil::post, which every callback goes through
    "${APP}/src/hr_protocol.cpp"
    "${APP}/src/pulse_link.cpp")
target_include_directories(btguide_ble PUBLIC "${REPO}" "${APP}/src")

dil_add_test(btguide_pulse_test
    SOURCES tst_pulse_link.cpp
    LIBS    btguide_ble)
