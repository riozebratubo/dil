# dil-test: manual-only (pictures to look at; a run without -update-goldens has nothing to compare with)
# Pictures of what stage 5 redrew. DIL_REPO picks the tree it is built from, so
# the same screen can be grabbed from an older commit (a git worktree).
#
#   cmake -S tools/stage5-look -B build/stage5-look
#   cmake --build build/stage5-look --config Release
#   build/stage5-look/Release/look.exe -update-goldens
cmake_minimum_required(VERSION 3.22)
project(stage5_look CXX C)

if(NOT DIL_REPO)
    get_filename_component(DIL_REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
endif()
include("${DIL_REPO}/dil/CMakeLists.txt")
include("${DIL_REPO}/dil/test/dil_test.cmake")

dil_add_test(look
    SOURCES ${CMAKE_CURRENT_LIST_DIR}/look.cpp
    DEFINES "OUT_DIR=\"${CMAKE_CURRENT_BINARY_DIR}/png\""
    DIL     ${CMAKE_CURRENT_LIST_DIR}/look.dil
    DIL_STYLE cupertino)
