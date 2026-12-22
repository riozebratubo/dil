# Toolchain file for the Mac target: Xcode's clang, a universal binary
# (arm64 + x86_64) for macOS 12 Monterey or later. Not a cross toolchain -- the Mac builds for itself -- but the
# one place the Mac build's choices are made. tools/macos/build-macos.sh passes:
#
#   -DCMAKE_TOOLCHAIN_FILE=dil/cmake/macos-clang.cmake [-DDIL_MACOS_ARCHS="arm64;x86_64"]
#
# DIL_MACOS_ARCHS narrows the slices (one architecture builds faster while developing; the shipped app is both).
# try_compile re-reads this file in a project of its own: hand it the choice.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES DIL_MACOS_ARCHS)
if(NOT DIL_MACOS_ARCHS)
    set(DIL_MACOS_ARCHS "arm64;x86_64")
endif()
set(CMAKE_OSX_ARCHITECTURES "${DIL_MACOS_ARCHS}" CACHE STRING "" FORCE)
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "" FORCE)
set(DIL_PLATFORM macos CACHE INTERNAL "")
set(DIL_MACOS_ARCHS "${DIL_MACOS_ARCHS}" CACHE INTERNAL "")

find_program(_dil_clang   NAMES clang   PATHS /usr/bin NO_DEFAULT_PATH)
find_program(_dil_clangxx NAMES clang++ PATHS /usr/bin NO_DEFAULT_PATH)
if(NOT _dil_clang OR NOT _dil_clangxx)
    message(FATAL_ERROR "DIL: Xcode's clang not found (xcode-select --install; tools/macos/bootstrap.sh)")
endif()
set(CMAKE_C_COMPILER      "${_dil_clang}")
set(CMAKE_CXX_COMPILER    "${_dil_clangxx}")
set(CMAKE_OBJCXX_COMPILER "${_dil_clangxx}")
set(CMAKE_OBJC_COMPILER   "${_dil_clang}")
