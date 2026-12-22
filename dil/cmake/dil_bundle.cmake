# dil_bundle.cmake -- a project that ships several programs as one Windows app.
#
# `build.ps1 -Platform windows` builds a project whose CMakeLists.txt calls
# dil_app(): one exe, in out\<app>-win64\. A bundle is a project made of
# several: DIL apps built as sub-builds of it, other CMake projects (with their
# own compiler), and whatever they make, all copied by build-windows.ps1 into
# that one folder. The bundle's CMakeLists.txt does not call dil_app() and does
# not include DIL's CMakeLists.txt; it includes this file after project():
#
#     cmake_minimum_required(VERSION 3.22)
#     include(<DIL repo>/dil-use.cmake)          # sets DIL_DIR, as for an app
#     project(mybundle LANGUAGES NONE)
#     set(DIL_APP_NAME mybundle)                 # the out folder: out\mybundle-win64
#     include(${DIL_DIR}/cmake/dil_bundle.cmake)
#
#     dil_bundle_app(viewer SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../viewer)
#     dil_bundle_app(setup  SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../setup)
#     ExternalProject_Add(engine ...)            # anything else, its own way
#
#     dil_bundle(MAIN  setup.exe   ${setup_EXE}
#                FILES viewer.exe  ${viewer_EXE}
#                      engine.dll  ${CMAKE_BINARY_DIR}/engine/bin/engine.dll)
#
# The bundle also needs a Manifest.json (its name, version and "platforms"), as
# any project build-windows.ps1 builds.
#
# dil_bundle_app(<name> SOURCE_DIR <dir> [CMAKE_ARGS <-D...>...] [DEPENDS <targets>...])
#     The DIL app in <dir>, configured and built in <build>/apps/<name> as
#     build-windows.ps1 would build it on its own: the same toolchain file,
#     generator, build mode (DIL_DEBUG), DIL_LOCAL, DIL_LLVM_BIN, and the OpenGL
#     switch. CMAKE_ARGS are passed on too. Sets, in the caller's scope:
#         <name>_EXE    the exe it makes (<dir>'s manifest "id" .exe)
#         <name>_PDB    its PDB (made only by a debug build)
#         <name>_ID     that id
#     DIL apps of a bundle are built one after another: each builds DIL's
#     shared dilc first, and two builds of it at once are not guarded against.
#
# dil_bundle(MAIN <name> <file> [FILES <name> <file>...])
#     What goes into out\<app>-win64[-debug]\: <file> copied as <name> (a name
#     may hold a folder: "data/x.bin"). MAIN is the exe that -Run starts and
#     -SignCert signs first; every .exe and .dll is signed. Writes
#     gen\dil_bundle.txt ("name<TAB>file", MAIN first) and marks the build a
#     bundle in its cache (DIL_WINDOWS_BUNDLE), which build-windows.ps1 reads.

include_guard(GLOBAL)
include(ExternalProject)

# The last dil_bundle_app() of this configure, for the next one to wait on (a
# global property, not the cache: a cached one would outlive the configure and
# make the first app wait on the last).
set_property(GLOBAL PROPERTY _DIL_BUNDLE_LAST "")
# Off until dil_bundle() is called in this configure.
set(DIL_WINDOWS_BUNDLE OFF CACHE INTERNAL "")

# The id a DIL app's exe is named after: WindowsManifest.json's "id", else Manifest.json's.
function(_dil_bundle_app_id out dir)
    set(_id "")
    foreach(_leaf Manifest.json WindowsManifest.json)
        set(_f "${dir}/${_leaf}")
        if(EXISTS "${_f}")
            file(READ "${_f}" _json)
            file(READ "${_f}" _head LIMIT 3 HEX)
            if(_head STREQUAL "efbbbf")
                string(SUBSTRING "${_json}" 3 -1 _json)
            endif()
            string(JSON _v ERROR_VARIABLE _err GET "${_json}" id)
            if(NOT _err AND _v)
                set(_id "${_v}")
            endif()
        endif()
    endforeach()
    if(NOT _id)
        message(FATAL_ERROR "dil_bundle_app: ${dir} has no \"id\" in Manifest.json or WindowsManifest.json, "
                            "so the exe it makes cannot be named")
    endif()
    set(${out} "${_id}" PARENT_SCOPE)
endfunction()

function(dil_bundle_app name)
    cmake_parse_arguments(ARG "" "SOURCE_DIR" "CMAKE_ARGS;DEPENDS" ${ARGN})
    if(NOT ARG_SOURCE_DIR)
        message(FATAL_ERROR "dil_bundle_app(${name}): SOURCE_DIR is required")
    endif()
    get_filename_component(_src "${ARG_SOURCE_DIR}" ABSOLUTE)
    if(NOT EXISTS "${_src}/CMakeLists.txt")
        message(FATAL_ERROR "dil_bundle_app(${name}): no CMakeLists.txt in ${_src}")
    endif()
    _dil_bundle_app_id(_id "${_src}")
    set(_bin "${CMAKE_BINARY_DIR}/apps/${name}")

    # What build-windows.ps1 passes an app's own configure, passed on.
    set(_args
        "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
        "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        "-DDIL_PLATFORM=windows"
        "-DDIL_LLVM_BIN=${DIL_LLVM_BIN}"
        "-DDIL_APP_VARIANT="
        "-DCMAKE_BUILD_TYPE=MinSizeRel"
        "-DDIL_DEBUG=${DIL_DEBUG}"
        "-DDIL_LOCAL=${DIL_LOCAL}"
        "-DDIL_WINDOWS_OPENGL=${DIL_WINDOWS_OPENGL}"
        ${ARG_CMAKE_ARGS})

    set(_deps ${ARG_DEPENDS})
    get_property(_prev GLOBAL PROPERTY _DIL_BUNDLE_LAST)
    if(_prev)
        list(APPEND _deps ${_prev})
    endif()

    ExternalProject_Add(${name}
        SOURCE_DIR       "${_src}"
        BINARY_DIR       "${_bin}"
        CMAKE_GENERATOR  "${CMAKE_GENERATOR}"
        CMAKE_ARGS       ${_args}
        DEPENDS          ${_deps}
        BUILD_ALWAYS     TRUE         # its own Ninja decides what is out of date
        INSTALL_COMMAND  ""
        BUILD_BYPRODUCTS "${_bin}/${_id}.exe"
        USES_TERMINAL_BUILD TRUE)     # its lines straight to the log, for progress
    set_property(GLOBAL PROPERTY _DIL_BUNDLE_LAST "${name}")

    set(${name}_EXE "${_bin}/${_id}.exe" PARENT_SCOPE)
    set(${name}_PDB "${_bin}/${_id}.pdb" PARENT_SCOPE)
    set(${name}_ID  "${_id}" PARENT_SCOPE)
endfunction()

function(dil_bundle)
    cmake_parse_arguments(ARG "" "" "MAIN;FILES" ${ARGN})
    list(LENGTH ARG_MAIN _n)
    if(NOT _n EQUAL 2)
        message(FATAL_ERROR "dil_bundle: MAIN takes a name and a file: MAIN setup.exe \${setup_EXE}")
    endif()
    list(LENGTH ARG_FILES _n)
    math(EXPR _odd "${_n} % 2")
    if(_odd)
        message(FATAL_ERROR "dil_bundle: FILES takes pairs, a name then a file")
    endif()

    set(_lines "")
    set(_all ${ARG_MAIN} ${ARG_FILES})
    list(LENGTH _all _n)
    math(EXPR _last "${_n} - 1")
    foreach(_i RANGE 0 ${_last} 2)
        math(EXPR _j "${_i} + 1")
        list(GET _all ${_i} _name)
        list(GET _all ${_j} _file)
        list(APPEND _lines "${_name}\t${_file}")
    endforeach()
    string(REPLACE ";" "\n" _text "${_lines}")
    file(WRITE "${CMAKE_BINARY_DIR}/gen/dil_bundle.txt" "${_text}\n")

    list(GET ARG_MAIN 0 _main)
    set(DIL_WINDOWS_BUNDLE ON CACHE INTERNAL "")
    set(DIL_WINDOWS_BUNDLE_MAIN "${_main}" CACHE INTERNAL "")
endfunction()
