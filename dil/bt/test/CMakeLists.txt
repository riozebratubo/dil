# dil-test: linux-only (tests\dil-test.ps1 skips it on Windows; it needs D-Bus, BlueZ or the Linux sysroot)
#
# dil::bt's BlueZ backend, tested against a mock org.bluez on a private
# `dbus-daemon --session`. A desktop project of its own; it never touches the system bus.
#
#   cmake -S dil/bt/test -B build/bt-test -G Ninja
#   cmake --build build/bt-test && ctest --test-dir build/bt-test --output-on-failure
#
# Cross: add -DCMAKE_TOOLCHAIN_FILE=dil/cmake/linux-clang.cmake -DDIL_LINUX_ARCH=aarch64 and run the
# binary under build/tools/qemu-aarch64-static -L build/sysroot-aarch64 (dbus-daemon is the host's).
#
cmake_minimum_required(VERSION 3.20)
project(dil_bt_bluez_test CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

include("${REPO}/dil/test/dil_test.cmake")
# Under the cross toolchain find_package(Threads) cannot link a test program: name the libraries (glibc 2.31 keeps
# pthread and dl separate).
add_library(dil_bt_threads INTERFACE)
if(CMAKE_CROSSCOMPILING)
    target_link_libraries(dil_bt_threads INTERFACE pthread dl)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(dil_bt_threads INTERFACE Threads::Threads)
endif()

add_library(dil_bt_bluez STATIC
    "${REPO}/dil/support/dil_dbus.cpp"
    "${REPO}/dil/bt/dil_bt_bluez.cpp"
    "${REPO}/dil/bt/dil_bt.cpp")
target_compile_features(dil_bt_bluez PUBLIC cxx_std_17)
target_include_directories(dil_bt_bluez PUBLIC "${REPO}")
target_compile_options(dil_bt_bluez PRIVATE -Wall -Wextra)

dil_add_test(bluez_test SOURCES bluez_test.cpp LIBS dil_bt_bluez dil_bt_threads LABELS bt)
