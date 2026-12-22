# dil-test: linux-only (tests\dil-test.ps1 skips it on Windows; it needs D-Bus, BlueZ or the Linux sysroot)
#
# The Vulkan backend against the GL one: the same draw lists through both backends'
# render_to_rgba(), compared within the Windows tolerance. Built with the Linux toolchain (the sysroot has the
# Vulkan, EGL and GL headers; both libraries are dlopen()ed at run time).
#
#   cmake -S dil/render/test/vulkan -B build/vk-test -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=$PWD/dil/cmake/linux-clang.cmake -DDIL_LINUX_ARCH=x86_64
#   cmake --build build/vk-test && build/vk-test/vulkan_test
#   DIL_VULKAN_DEVICE=llvmpipe build/vk-test/vulkan_test       # on lavapipe
#
cmake_minimum_required(VERSION 3.20)
project(dil_vulkan_test CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)
include("${REPO}/dil/test/dil_test.cmake")
find_package(Threads REQUIRED)

# The built-in shaders' SPIR-V, from dilc (build it with ./build.sh --tools).
set(DILC "${REPO}/build/dilc/bin/dilc" CACHE FILEPATH "dilc")
set(_vk "${CMAKE_BINARY_DIR}/gen/vk")
add_custom_command(
    OUTPUT  "${_vk}/dil_spirv_builtins.h"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_vk}"
    COMMAND "${DILC}" --spirv-builtins "${_vk}/dil_spirv_builtins.h"
    DEPENDS "${DILC}"
    VERBATIM)

add_library(dil_render_vk STATIC
    "${REPO}/dil/render/dil_draw.cpp"
    "${REPO}/dil/render/dil_font.cpp"
    "${REPO}/dil/render/dil_path.cpp"
    "${REPO}/dil/render/dil_path_split.cpp"
    "${REPO}/dil/render/dil_layer_fx.cpp"
    "${REPO}/dil/render/dil_gl.cpp"
    "${REPO}/dil/render/dil_gpu.cpp"
    "${REPO}/dil/render/dil_vulkan.cpp"
    "${REPO}/dil/support/dil_dl.cpp"
    "${REPO}/dil/support/linux/dil_egl.cpp"
    # dilc's own SPIR-V emitter, for the ShaderEffect case.
    "${REPO}/dil/compiler/dil_spirv.cpp"
    "${REPO}/dil/compiler/dil_glsl_subset.cpp"
    "${_vk}/dil_spirv_builtins.h")
target_compile_features(dil_render_vk PUBLIC cxx_std_17)
target_include_directories(dil_render_vk PUBLIC "${REPO}" PRIVATE "${_vk}")
target_compile_definitions(dil_render_vk PUBLIC DIL_GPU_DISPATCH DIL_HAVE_VULKAN DIL_LINUX=1)
target_link_libraries(dil_render_vk PUBLIC dl Threads::Threads)

dil_add_test(vulkan_test SOURCES vulkan_test.cpp LIBS dil_render_vk LABELS vulkan
             DEFINES DIL_REPO_DEFAULT="${REPO}")
