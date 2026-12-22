# What DIL does today, recorded so that rewritten code can be held to it.
# See README.md.
cmake_minimum_required(VERSION 3.22)
project(dil_snapshots CXX C)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${REPO}/dil/CMakeLists.txt")
include("${REPO}/dil/test/dil_test.cmake")

dil_add_test(doc_snapshot
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/doc/doc_snapshot.cpp
    INCLUDES ${CMAKE_CURRENT_LIST_DIR}
    DEFINES "SNAPSHOT_ROOT=\"${CMAKE_CURRENT_LIST_DIR}/doc\""
    DIL     ${CMAKE_CURRENT_LIST_DIR}/doc/doc_host.dil)

dil_add_test(values_snapshot
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/values/values_snapshot.cpp
    INCLUDES ${CMAKE_CURRENT_LIST_DIR}
    DEFINES "SNAPSHOT_ROOT=\"${CMAKE_CURRENT_LIST_DIR}/values\""
    DIL     ${CMAKE_CURRENT_LIST_DIR}/values/values.dil)
