# dil-test: linux-only (tests\dil-test.ps1 skips it on Windows; it needs D-Bus, BlueZ or the Linux sysroot)
#
# dil::platform's Linux services suite: a mock portal, Secret Service and file
# manager on a private dbus-daemon, plus a few read-only checks against the real session bus.
#
#   cmake -S dil/platform/test/linux -B build/linux-services-test -G Ninja
#   cmake --build build/linux-services-test && ctest --test-dir build/linux-services-test --output-on-failure
#
# Cross: -DCMAKE_TOOLCHAIN_FILE=dil/cmake/linux-clang.cmake -DDIL_LINUX_ARCH=aarch64 (run under qemu).
#
cmake_minimum_required(VERSION 3.20)
project(dil_linux_services_test CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)

include("${REPO}/dil/test/dil_test.cmake")
find_package(Threads REQUIRED)

# What the services stand on, without the whole runtime: D-Bus, the pick/secret/locations hooks, and the
# platform folders. dil_screen.cpp and dil_pick.cpp are the hook tables themselves.
add_library(dil_linux_services STATIC
    "${REPO}/dil/platform/dil_platform_linux.cpp"
    "${REPO}/dil/support/dil_dbus.cpp"
    "${REPO}/dil/support/dil_secret.cpp"
    "${REPO}/dil/platform/dil_platform_desktop.cpp"
    "${REPO}/dil/runtime/dil_pick.cpp"
    "${REPO}/dil/runtime/dil_screen.cpp"
    "${REPO}/dil/runtime/dil_i18n.cpp")   # dil_screen.cpp's globals_epoch() reads i18n::version()
target_compile_features(dil_linux_services PUBLIC cxx_std_17)
target_include_directories(dil_linux_services PUBLIC "${REPO}")
target_compile_options(dil_linux_services PRIVATE -Wall -Wextra)
# dil_secret.cpp's Secret Service branch is the Linux desktop layer's (DIL_LINUX_DESKTOP, as dil_support has it).
target_compile_definitions(dil_linux_services PRIVATE DIL_LINUX_DESKTOP=1)

dil_add_test(linux_services_test SOURCES linux_services_test.cpp LIBS dil_linux_services Threads::Threads pthread dl LABELS linux)
