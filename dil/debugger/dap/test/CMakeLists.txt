# DILdbg's DAP client: the framing, a recorded lldb-dap
# transcript replayed by a fake adapter (request/response matching, events,
# typed results), cancellation, the adapter dying, and -- when a debug build of
# the calculator and the fetched lldb-dap are there -- the real thing: launch,
# a breakpoint on a .dil line, the stack, variables, next, terminate.
# A desktop suite with no DIL; tests\dil-test.ps1 finds it.
cmake_minimum_required(VERSION 3.20)
project(dil_dap_test CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${REPO}/dil/test/dil_test.cmake")

add_library(dil_dap_lib STATIC
    "${REPO}/dil/debugger/dap/dil_dap.cpp"
    "${REPO}/dil/process/dil_process.cpp"
    "${REPO}/dil/json/dil_json.cpp")
target_compile_features(dil_dap_lib PUBLIC cxx_std_17)
target_include_directories(dil_dap_lib PUBLIC "${REPO}")
if(MSVC)
    target_compile_options(dil_dap_lib PRIVATE /utf-8 /W3)
    target_compile_definitions(dil_dap_lib PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(dil_dap_lib PUBLIC Threads::Threads)
endif()

dil_add_test(dap_test SOURCES dap_test.cpp LIBS dil_dap_lib LABELS debugger
    DEFINES "DIL_REPO=\"${REPO}\"")
