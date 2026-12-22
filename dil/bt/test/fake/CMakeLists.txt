#
# dil::bt::Link and the fake backend (dil_bt_fake.cpp), on DIL Test: no radio,
# no screen, any desktop.
#
#     cmake -S dil\bt\test\fake -B build\bt-fake-test
#     cmake --build build\bt-fake-test --config Debug
#     ctest --test-dir build\bt-fake-test -C Debug --output-on-failure
#
# (or: .\tests\dil-test.ps1 -Suites dil\bt\test\fake)
#
cmake_minimum_required(VERSION 3.20)
project(dil_bt_fake_test CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

include("${REPO}/dil/test/dil_test.cmake")

add_library(dil_bt_fake_backend STATIC
    "${REPO}/dil/bt/dil_bt.cpp"          # uuid(), power_name()
    "${REPO}/dil/bt/dil_bt_fake.cpp"     # Scan, Gatt, power() ... over fake::Peripheral
    "${REPO}/dil/bt/dil_bt_link.cpp"
    "${REPO}/dil/runtime/dil_after.cpp") # dil::after / dil::post
target_include_directories(dil_bt_fake_backend PUBLIC "${REPO}")

dil_add_test(bt_fake_link_test
    SOURCES link_fake_test.cpp
    LIBS    dil_bt_fake_backend)
