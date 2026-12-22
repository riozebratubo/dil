# dil::doc::css against cases.txt.
#   cmake -S . -B ../../build/css-cascade
#   cmake --build ../../build/css-cascade --config Release
#   ../../build/css-cascade/Release/cascade_test cases.txt
cmake_minimum_required(VERSION 3.22)
project(dil_css_cascade_test CXX)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

add_executable(cascade_test
    cascade_test.cpp
    ${REPO}/dil/doc/dil_html_token.cpp
    ${REPO}/dil/doc/dil_html_tree.cpp
    ${REPO}/dil/doc/dil_style_syntax.cpp
    ${REPO}/dil/doc/dil_style_select.cpp
    ${REPO}/dil/doc/dil_style.cpp)
target_include_directories(cascade_test PRIVATE ${REPO})
target_compile_features(cascade_test PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(cascade_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(cascade_test PRIVATE -Wall -Wextra)
endif()
