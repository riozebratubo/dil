# A CMake toolchain file for a Linux board with no window system (dil_embedded_app()'s
# BOARD linuxfb), built with a GNU cross-compiler:
#
#   cmake -S samples/thermostat -B build/thermostat-linuxfb -G Ninja
#         -DCMAKE_TOOLCHAIN_FILE=dil/cmake/embedded-linux-gcc.cmake
#         -DDIL_EMBEDDED_GCC=<the toolchain's folder>  [-DDIL_EMBEDDED_TRIPLE=aarch64-none-linux-gnu]
#         -DDIL_SOFT=ON -DDIL_BOARD=linuxfb
#
# Nothing of the desktop's Linux build is used (dil/cmake/linux-clang.cmake, its sysroot, its
# Wayland and X11 layers): the app links against libc and nothing else. Linked statically by
# default, so one file is all that goes on the board whatever C library its image has;
# -DDIL_EMBEDDED_STATIC=OFF links the usual way.
set(CMAKE_SYSTEM_NAME Linux)

if(NOT DIL_EMBEDDED_TRIPLE)
    set(DIL_EMBEDDED_TRIPLE "aarch64-none-linux-gnu")
endif()
if(DIL_EMBEDDED_TRIPLE MATCHES "^aarch64")
    set(CMAKE_SYSTEM_PROCESSOR aarch64)
elseif(DIL_EMBEDDED_TRIPLE MATCHES "^arm")
    set(CMAKE_SYSTEM_PROCESSOR arm)
endif()
if(NOT DIL_EMBEDDED_GCC)
    message(FATAL_ERROR "embedded-linux-gcc.cmake: -DDIL_EMBEDDED_GCC=<folder of the cross-compiler> (the one with bin/${DIL_EMBEDDED_TRIPLE}-g++)")
endif()
# try_compile() runs this file again in a project of its own, which must be told the same.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES DIL_EMBEDDED_GCC DIL_EMBEDDED_TRIPLE DIL_EMBEDDED_STATIC)

set(_ext "")
if(CMAKE_HOST_WIN32)
    set(_ext ".exe")
endif()
set(CMAKE_C_COMPILER   "${DIL_EMBEDDED_GCC}/bin/${DIL_EMBEDDED_TRIPLE}-gcc${_ext}")
set(CMAKE_CXX_COMPILER "${DIL_EMBEDDED_GCC}/bin/${DIL_EMBEDDED_TRIPLE}-g++${_ext}")
set(CMAKE_AR           "${DIL_EMBEDDED_GCC}/bin/${DIL_EMBEDDED_TRIPLE}-ar${_ext}" CACHE FILEPATH "")
set(CMAKE_RANLIB       "${DIL_EMBEDDED_GCC}/bin/${DIL_EMBEDDED_TRIPLE}-ranlib${_ext}" CACHE FILEPATH "")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

if(NOT DEFINED DIL_EMBEDDED_STATIC OR DIL_EMBEDDED_STATIC)
    set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
endif()
