# DIL's Windows toolchain: clang-cl + lld-link, the default of
# `build.ps1 -Platform windows`. clang-cl is the same
# compiler family as the NDK's clang, so the size flags carry over almost
# unchanged (dil/CMakeLists.txt, DIL_SIZE_FLAGS under DIL_PLATFORM=windows).
#
# Needs the Visual Studio environment (INCLUDE, LIB, PATH for the Windows SDK):
# build.ps1 runs CMake inside vcvars64.bat. DIL_LLVM_BIN is the folder holding
# clang-cl.exe and lld-link.exe -- the LLVM that ships with Visual Studio.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)

# CMake's own compiler checks run this file again in a sub-project.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES DIL_LLVM_BIN)

if(NOT DIL_LLVM_BIN)
    message(FATAL_ERROR "DIL: -DDIL_LLVM_BIN=<folder with clang-cl.exe> is required by "
                        "windows-clang-cl.cmake (build.ps1 -Platform windows passes it)")
endif()

set(CMAKE_C_COMPILER   "${DIL_LLVM_BIN}/clang-cl.exe")
set(CMAKE_CXX_COMPILER "${DIL_LLVM_BIN}/clang-cl.exe")
set(CMAKE_LINKER       "${DIL_LLVM_BIN}/lld-link.exe")
set(CMAKE_AR           "${DIL_LLVM_BIN}/llvm-lib.exe")
set(CMAKE_C_COMPILER_TARGET   x86_64-pc-windows-msvc)
set(CMAKE_CXX_COMPILER_TARGET x86_64-pc-windows-msvc)

# The static CRT (decision 18): nothing to install beside the exe.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")

# The size flags are DIL's own (DIL_SIZE_FLAGS); keep CMake's from fighting them.
set(CMAKE_C_FLAGS_MINSIZEREL   "/DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_MINSIZEREL "/DNDEBUG" CACHE STRING "" FORCE)

set(DIL_TOOLCHAIN_COMPILER "clang-cl")

# lld-link rather than link.exe (CMake 3.29 and later; needed for -flto).
set(CMAKE_LINKER_TYPE LLD)
