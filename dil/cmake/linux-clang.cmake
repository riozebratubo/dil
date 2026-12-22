# Toolchain file for the Linux target: clang + lld against a
# Debian 11 sysroot, so the binary only needs glibc 2.31 and runs on any distribution
# from 2020 on. build.sh passes:
#
#   -DCMAKE_TOOLCHAIN_FILE=dil/cmake/linux-clang.cmake -DDIL_LINUX_ARCH=x86_64|aarch64
#   [-DDIL_LINUX_SYSROOT=<dir>]   default build/sysroot-<arch> (tools/linux/make-sysroot.py)
#
# The C++ runtime is static (-static-libstdc++ -static-libgcc, Q3): DIL uses little of it and
# the baseline's libstdc++ is old. Everything else a desktop app needs (Wayland, X11, EGL,
# Vulkan, curl, ...) is dlopen()ed, so the link line has only libc, libm, libdl, libpthread
# and librt.
if(NOT DIL_LINUX_ARCH)
    execute_process(COMMAND uname -m OUTPUT_VARIABLE DIL_LINUX_ARCH OUTPUT_STRIP_TRAILING_WHITESPACE)
endif()
get_filename_component(_dil_repo "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT DIL_LINUX_SYSROOT)
    set(DIL_LINUX_SYSROOT "${_dil_repo}/build/sysroot-${DIL_LINUX_ARCH}")
endif()
if(NOT EXISTS "${DIL_LINUX_SYSROOT}/usr/include/stdio.h")
    message(FATAL_ERROR "DIL: no sysroot at ${DIL_LINUX_SYSROOT}; run tools/linux/make-sysroot.py ${DIL_LINUX_ARCH}")
endif()

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR ${DIL_LINUX_ARCH})
set(DIL_PLATFORM linux CACHE INTERNAL "")

find_program(_dil_clang   NAMES clang   clang-18 REQUIRED)
find_program(_dil_clangxx NAMES clang++ clang++-18 REQUIRED)
# lld and llvm-ar must be the compiler's own LLVM: with LTO the objects are bitcode, which an older LLVM
# cannot read (the NDK r27's LLVM 18 beside a system clang 21 fails with "Invalid attribute group entry").
# So the compiler's directory first (/usr/bin/clang -> /usr/lib/llvm-<n>/bin), then PATH, then the
# Android NDK's (every machine that builds the APKs has one).
get_filename_component(_dil_clang_real "${_dil_clang}" REALPATH)
get_filename_component(_dil_llvm_bin "${_dil_clang_real}" DIRECTORY)
find_program(_dil_lld NAMES ld.lld lld HINTS "${_dil_llvm_bin}" NO_DEFAULT_PATH)
if(NOT _dil_lld)
    find_program(_dil_lld NAMES ld.lld lld ld.lld-18
        PATHS "$ENV{ANDROID_NDK_HOME}/toolchains/llvm/prebuilt/linux-x86_64/bin")
endif()
if(NOT _dil_lld)
    file(GLOB _ndk_lld "$ENV{HOME}/android-ndk-*/android-ndk-*/toolchains/llvm/prebuilt/linux-x86_64/bin/ld.lld"
                       "$ENV{HOME}/Android/Sdk/ndk/*/toolchains/llvm/prebuilt/linux-x86_64/bin/ld.lld")
    list(SORT _ndk_lld)
    list(REVERSE _ndk_lld)
    list(GET _ndk_lld 0 _dil_lld)
endif()
if(NOT _dil_lld)
    message(FATAL_ERROR "DIL: ld.lld not found (apt install lld, or point ANDROID_NDK_HOME at an NDK)")
endif()

set(CMAKE_C_COMPILER   "${_dil_clang}")
set(CMAKE_CXX_COMPILER "${_dil_clangxx}")
set(CMAKE_ASM_COMPILER "${_dil_clang}")
set(_t --target=${DIL_LINUX_ARCH}-linux-gnu --sysroot=${DIL_LINUX_SYSROOT})
file(GLOB _gcc_dirs "${DIL_LINUX_SYSROOT}/usr/lib/gcc/${DIL_LINUX_ARCH}-linux-gnu/*")
list(SORT _gcc_dirs)
list(REVERSE _gcc_dirs)
list(GET _gcc_dirs 0 _gcc_dir)
string(JOIN " " _flags ${_t} --gcc-install-dir=${_gcc_dir})
set(CMAKE_C_FLAGS_INIT   "${_flags}")
set(CMAKE_CXX_FLAGS_INIT "${_flags}")
set(_ld "-fuse-ld=lld --ld-path=${_dil_lld} -static-libgcc -Wl,--as-needed -Wl,-z,relro -Wl,-z,now")
set(CMAKE_EXE_LINKER_FLAGS_INIT    "${_ld} -static-libstdc++")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_ld} -static-libstdc++")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_ld} -static-libstdc++")

find_program(CMAKE_AR     NAMES llvm-ar   llvm-ar-18   HINTS "${_dil_llvm_bin}" "${_dil_lld}/.." REQUIRED)
find_program(CMAKE_RANLIB NAMES llvm-ranlib llvm-ranlib-18 HINTS "${_dil_llvm_bin}" "${_dil_lld}/.." )
find_program(CMAKE_NM     NAMES llvm-nm   llvm-nm-18   HINTS "${_dil_llvm_bin}" "${_dil_lld}/.." )
find_program(CMAKE_STRIP  NAMES llvm-strip llvm-strip-18 HINTS "${_dil_llvm_bin}" "${_dil_lld}/.." )
find_program(CMAKE_OBJDUMP NAMES llvm-objdump llvm-objdump-18 HINTS "${_dil_llvm_bin}" "${_dil_lld}/.." )

set(CMAKE_FIND_ROOT_PATH "${DIL_LINUX_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
# Debian keeps libraries in usr/lib/<triple>: say which, so find_library() looks there.
set(CMAKE_LIBRARY_ARCHITECTURE "${DIL_LINUX_ARCH}-linux-gnu")
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

# What dil/CMakeLists.txt and the checks need to know.
set(DIL_LINUX_SYSROOT "${DIL_LINUX_SYSROOT}" CACHE INTERNAL "")
set(DIL_LINUX_ARCH "${DIL_LINUX_ARCH}" CACHE INTERNAL "")
set(DIL_LINUX_LLD "${_dil_lld}" CACHE INTERNAL "")
