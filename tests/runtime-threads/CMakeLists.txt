# Threads the runtime hands out (review 2026-11-01): dil::SerialWorker, stopped
# or destroyed from one of its own tasks. A desktop suite with no DIL;
# tests\dil-test.ps1 finds it through dil_add_test().
#
#   cmake -S tests/runtime-threads -B build/runtime-threads
#   cmake --build build/runtime-threads && ctest --test-dir build/runtime-threads --output-on-failure
#
cmake_minimum_required(VERSION 3.20)
project(dil_runtime_threads CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/test/dil_test.cmake")

add_library(dil_worker_lib STATIC "${REPO}/dil/runtime/dil_worker.cpp")
target_compile_features(dil_worker_lib PUBLIC cxx_std_17)
target_include_directories(dil_worker_lib PUBLIC "${REPO}")
if(UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(dil_worker_lib PUBLIC Threads::Threads)
endif()

# dil::async: the pool, the worker's queue it can run on, and the signals an
# owner's going is told by.
add_library(dil_async_lib STATIC
    "${REPO}/dil/runtime/dil_async.cpp"
    "${REPO}/dil/runtime/dil_signal.cpp")
target_compile_features(dil_async_lib PUBLIC cxx_std_17)
target_include_directories(dil_async_lib PUBLIC "${REPO}")
target_link_libraries(dil_async_lib PUBLIC dil_worker_lib)

dil_add_test(async_test SOURCES "${CMAKE_CURRENT_LIST_DIR}/async_test.cpp" LIBS dil_async_lib LABELS runtime)

dil_add_test(worker_test SOURCES "${CMAKE_CURRENT_LIST_DIR}/worker_test.cpp" LIBS dil_worker_lib LABELS runtime)

dil_add_test(guarded_test SOURCES "${CMAKE_CURRENT_LIST_DIR}/guarded_test.cpp" LABELS runtime)
