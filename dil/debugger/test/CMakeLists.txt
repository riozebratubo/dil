# DILdbg end to end: the real screen (dildbg.dil) in the
# test harness, its engine driving the real lldb-dap against the calculator's
# debug build -- a breakpoint on a .dil binding, the stop, frames named from the
# .dilmap, `self` and its DIL properties, a watch, a step, a breakpoint in a key
# handler hit by a tap the test sends the calculator, stop. Skipped when the
# debug build or lldb-dap is not there (tools/dil-debugger/fetch_llvm.sh;
# build.ps1 samples\calculator -Platform windows -Debug).
cmake_minimum_required(VERSION 3.22)
project(dildbg_test CXX C)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

# dil_app()'s PROCESS, for the screen's dil_support (dil_process.cmake).
set(DIL_PROCESS TRUE)

dil_add_test(dildbg_test
    SOURCES dildbg_test.cpp
            "${REPO}/dil/debugger/src/dildbg_engine.cpp"
            "${REPO}/dil/debugger/src/dildbg_text.cpp"
            "${REPO}/dil/debugger/src/dildbg_dilmap.cpp"
            "${REPO}/dil/debugger/src/dildbg_inspect.cpp"
            "${REPO}/dil/debugger/src/dildbg_platform_win32.cpp"
            "${REPO}/dil/debugger/dap/dil_dap.cpp"
    DIL "${REPO}/dil/debugger/dildbg.dil"
    DIL_STYLE fluent
    LABELS debugger
    DEFINES "DIL_REPO=\"${REPO}\"")
