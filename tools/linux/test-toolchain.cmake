# The cross toolchain for test programs (tests/dil-test.sh --arch aarch64): dil/cmake/linux-clang.cmake's
# compiler, sysroot and lld, but not its DIL_PLATFORM=linux -- a dil_add_test() program is a headless desktop
# program, built as the host-native x86_64 run builds it, not a Linux app with a window system behind it.
include("${CMAKE_CURRENT_LIST_DIR}/../../dil/cmake/linux-clang.cmake")
set(DIL_PLATFORM "" CACHE INTERNAL "")
# glibc 2.31 keeps threads in libpthread; FindThreads' probe is a static library here (the toolchain's
# CMAKE_TRY_COMPILE_TARGET_TYPE), so it cannot tell. Every test program links with -pthread.
set(THREADS_PREFER_PTHREAD_FLAG ON)
# ctest runs another architecture's tests under qemu (decision 4: qemu only), with the sysroot as its root.
cmake_host_system_information(RESULT _dil_host_arch QUERY OS_PLATFORM)
if(NOT DIL_LINUX_ARCH STREQUAL _dil_host_arch)
    get_filename_component(_dil_test_repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
    set(CMAKE_CROSSCOMPILING_EMULATOR
        "${_dil_test_repo}/build/tools/qemu-${DIL_LINUX_ARCH}-static;-L;${DIL_LINUX_SYSROOT}")
endif()
string(APPEND CMAKE_EXE_LINKER_FLAGS_INIT " -pthread")
# Tests keep exceptions and link the C++ runtime statically, as the app does: the sysroot's libstdc++.so is
# glibc 2.31's and the runs are under qemu with that sysroot.
