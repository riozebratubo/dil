#
# Controls audit (2026-10-18): one headless executable, every probe
# gen_probes.py wrote plus the ControlsGallery, driven by audit_main.cpp.
#
#   python tests/regress/controls-audit-1018/gen_probes.py
#   cmake -S tests/regress/controls-audit-1018 -B build/controls-audit -A x64 -DDIL_PREBUILT_DILC=ON
#   cmake --build build/controls-audit --config Release --parallel
#   build\controls-audit\Release\controls_audit.exe --perf
#
# The Debug config is the memory run (CRT debug heap); -DDIL_AUDIT_ASAN=ON
# adds /fsanitize=address to everything in the project, runtime included, for
# the --exercise and --gallery storms. DIL_AUDIT_STYLE picks the style
# (material by default).
#
cmake_minimum_required(VERSION 3.22)
project(dil_controls_audit CXX)

get_filename_component(AUDIT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

set(DIL_AUDIT_STYLE "material" CACHE STRING "controls style under audit")
option(DIL_AUDIT_ASAN "compile the whole project with /fsanitize=address" OFF)

if(DIL_AUDIT_ASAN AND MSVC)
    add_compile_options(/fsanitize=address /Zi)
    # ASAN and incremental linking do not mix; edit-and-continue neither.
    # /DEBUG keeps symbols so ASAN reports name frames (LNK4302 otherwise).
    add_link_options(/INCREMENTAL:NO /DEBUG)
    string(REPLACE "/RTC1" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
endif()

include("${AUDIT_ROOT}/dil/CMakeLists.txt")

file(GLOB AUDIT_PROBES "${CMAKE_CURRENT_LIST_DIR}/probes/probe_*.dil")

dil_add_test(controls_audit
    NO_MAIN
    SOURCES  audit_main.cpp
    DIL      ${AUDIT_PROBES}
             "${AUDIT_ROOT}/samples/demo/controls_gallery.dil"
    DIL_STYLE "${DIL_AUDIT_STYLE}"
    INCLUDES "${CMAKE_CURRENT_LIST_DIR}/probes"
    DEFINES  AUDIT_ROOT_DIR="${AUDIT_ROOT}"
    ARGS     --quick --perf)
