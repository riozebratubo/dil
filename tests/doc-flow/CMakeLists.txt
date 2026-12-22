# dil::doc's model against what the old engine counted.
#   cmake -S . -B ../../build/doc-flow
#   cmake --build ../../build/doc-flow --config Release
#   ../../build/doc-flow/Release/flow_test ../snapshots/doc/positions/cases.txt expected.txt
#   ../../build/doc-flow/Release/flow_test --records ../snapshots/doc
cmake_minimum_required(VERSION 3.22)
project(dil_doc_flow_test CXX)
get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

add_executable(flow_test
    flow_test.cpp
    ${REPO}/dil/doc/dil_html_token.cpp
    ${REPO}/dil/doc/dil_html_tree.cpp
    ${REPO}/dil/doc/dil_style_syntax.cpp
    ${REPO}/dil/doc/dil_style_select.cpp
    ${REPO}/dil/doc/dil_style.cpp
    ${REPO}/dil/doc/dil_flow.cpp)
target_include_directories(flow_test PRIVATE ${REPO})
target_compile_features(flow_test PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(flow_test PRIVATE /W4 /utf-8)
else()
    target_compile_options(flow_test PRIVATE -Wall -Wextra)
endif()
