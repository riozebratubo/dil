# DIL's Windows toolchain, MSVC: the opt-in of `build.ps1 -Platform windows
# -Compiler msvc`. The fallback for the day clang-cl
# and something in third_party disagree. cl.exe and link.exe come from the
# Visual Studio environment build.ps1 runs CMake in.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
set(CMAKE_C_FLAGS_MINSIZEREL   "/DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_MINSIZEREL "/DNDEBUG" CACHE STRING "" FORCE)

set(DIL_TOOLCHAIN_COMPILER "msvc")
