# dil::doc::html against web-platform-tests' tree construction files.
#   python fetch.py
#   cmake -S . -B ../../build/html-parser
#   cmake --build ../../build/html-parser --config Release
#   ../../build/html-parser/Release/tree_test wpt-resources
cmake_minimum_required(VERSION 3.22)
project(dil_html_tree_test CXX)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

add_executable(tree_test
    tree_test.cpp
    ${REPO}/dil/doc/dil_html_token.cpp
    ${REPO}/dil/doc/dil_html_tree.cpp)
target_include_directories(tree_test PRIVATE ${REPO})
target_compile_features(tree_test PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(tree_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(tree_test PRIVATE -Wall -Wextra)
endif()
