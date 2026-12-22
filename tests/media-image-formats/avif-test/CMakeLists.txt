# The AVIF check's build: dav1d through the same dil_dav1d_library() an app's
# build uses (dil/cmake/dil_image_formats.cmake), so this also proves that
# builds; then dil_avif.cpp and dil_heif.cpp, and the test.
#
#   tests\media-image-formats\avif-test.ps1
cmake_minimum_required(VERSION 3.22)
project(dil_avif_test C CXX)

get_filename_component(_repo "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${_repo}/dil/cmake/dil_image_formats.cmake")
dil_dav1d_library("${_repo}/dil" _dav1d)

add_executable(avif-test
    "${CMAKE_CURRENT_LIST_DIR}/../avif-test.cpp"
    "${_repo}/dil/runtime/dil_avif.cpp"
    "${_repo}/dil/runtime/dil_heif.cpp")
target_include_directories(avif-test PRIVATE "${_repo}")
target_link_libraries(avif-test PRIVATE ${_dav1d})
target_compile_features(avif-test PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(avif-test PRIVATE /W4 /WX /EHsc)
    target_compile_definitions(avif-test PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# The fuzzer: DIL's AVIF and HEIF code under AddressSanitizer, over the same
# dav1d (not instrumented: it is fuzzed upstream).
add_executable(avif-fuzz
    "${CMAKE_CURRENT_LIST_DIR}/../avif-fuzz.cpp"
    "${_repo}/dil/runtime/dil_avif.cpp"
    "${_repo}/dil/runtime/dil_heif.cpp")
target_include_directories(avif-fuzz PRIVATE "${_repo}")
target_link_libraries(avif-fuzz PRIVATE ${_dav1d})
target_compile_features(avif-fuzz PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(avif-fuzz PRIVATE /W4 /EHsc /Zi /fsanitize=address)
    target_link_options(avif-fuzz PRIVATE /INCREMENTAL:NO)
    target_compile_definitions(avif-fuzz PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
