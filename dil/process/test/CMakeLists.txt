# dil::process: a child that echoes, one that floods its
# output, exit codes, kill, a child that never reads its input, the environment
# and the working directory, a program that will not start, and the command-line
# quoting. A desktop suite with no DIL; tests\dil-test.ps1 finds it.
#
#   cmake -S dil/process/test -B build/process-test
#   cmake --build build/process-test && ctest --test-dir build/process-test --output-on-failure
#
cmake_minimum_required(VERSION 3.20)
project(dil_process_test CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/test/dil_test.cmake")

add_library(dil_process_lib STATIC
    "${REPO}/dil/process/dil_process.cpp"
    "${REPO}/dil/process/dil_process_object.cpp")
target_compile_features(dil_process_lib PUBLIC cxx_std_17)
target_include_directories(dil_process_lib PUBLIC "${REPO}")
if(MSVC)
    target_compile_options(dil_process_lib PRIVATE /utf-8 /W3)
    target_compile_definitions(dil_process_lib PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(dil_process_lib PUBLIC Threads::Threads)
endif()

# The program the tests start: one mode per argument (process_child.cpp).
add_executable(process_child process_child.cpp)
target_compile_features(process_child PRIVATE cxx_std_17)

dil_add_test(process_test SOURCES process_test.cpp LIBS dil_process_lib LABELS process
    DEFINES "DIL_PROCESS_CHILD=\"$<TARGET_FILE:process_child>\"")
add_dependencies(process_test process_child)
