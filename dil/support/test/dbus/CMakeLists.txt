# dil-test: linux-only (tests\dil-test.ps1 skips it on Windows; it needs D-Bus, BlueZ or the Linux sysroot)
#
# dil::dbus's conformance suite. A desktop project of its
# own; it starts a private `dbus-daemon --session` and never touches the user's
# bus.
#
#   cmake -S dil/support/test/dbus -B build/dbus-test -G Ninja
#   cmake --build build/dbus-test && ctest --test-dir build/dbus-test --output-on-failure
#
# -DDIL_DBUS_SANITIZE=ON builds everything with AddressSanitizer and UBSan.
#
cmake_minimum_required(VERSION 3.20)
project(dil_dbus_test CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)

option(DIL_DBUS_SANITIZE "build with -fsanitize=address,undefined" OFF)
if(DIL_DBUS_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined -g)
    add_link_options(-fsanitize=address,undefined)
endif()

include("${REPO}/dil/test/dil_test.cmake")
find_package(Threads REQUIRED)

add_library(dil_dbus STATIC "${REPO}/dil/support/dil_dbus.cpp")
target_compile_features(dil_dbus PUBLIC cxx_std_17)
target_include_directories(dil_dbus PUBLIC "${REPO}")
target_compile_options(dil_dbus PRIVATE -Wall -Wextra)

dil_add_test(dbus_test SOURCES dbus_test.cpp LIBS dil_dbus Threads::Threads LABELS dbus)
