#
# DILdbg -- a graphical debugger for DIL apps, written in DIL.
#
#     .\build.ps1 -Project dil\debugger -Platform windows     # -> out\debugger-win64\dildbg.exe
#
# It drives LLDB's lldb-dap (dil/third_party/lldb, fetched by
# tools/dil-debugger/fetch_llvm.sh, or DIL_LLDB_DAP) and debugs a DIL app built
# with build.ps1 -Debug, on Windows or on an Android phone over adb. Windows
# only, like the debugger it is (decision 2). PROCESS is dil::process, which
# runs lldb-dap, build.ps1 and adb.
#
cmake_minimum_required(VERSION 3.22)
project(debugger CXX C)

include(${CMAKE_CURRENT_SOURCE_DIR}/../CMakeLists.txt)

# The few things DILdbg needs from the OS (a folder picker, a detached start,
# PATH): Windows', or the POSIX one for Linux and macOS.
if(WIN32)
    set(DILDBG_PLATFORM_SRC src/dildbg_platform_win32.cpp)
else()
    set(DILDBG_PLATFORM_SRC src/dildbg_platform_posix.cpp)
endif()

dil_app(
    SOURCES main.cpp
            src/dildbg_engine.cpp
            src/dildbg_text.cpp
            src/dildbg_dilmap.cpp
            src/dildbg_inspect.cpp
            ${DILDBG_PLATFORM_SRC}
            dap/dil_dap.cpp
    DIL     ${CMAKE_CURRENT_SOURCE_DIR}/dildbg.dil
    STYLE   fluent
    PROCESS)
