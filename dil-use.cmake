# dil-use.cmake -- which DIL an app builds against, from its Manifest.json.
#
# An app's CMakeLists.txt includes this BEFORE project(), and DIL itself after it -- an app outside this
# repository through find-dil.cmake, which first finds the DIL checkout (BUILD.md, "Which DIL builds an
# app"):
#
#     cmake_minimum_required(VERSION 3.22)
#     include(${CMAKE_CURRENT_SOURCE_DIR}/../../dil-use.cmake)
#     project(myapp LANGUAGES CXX C)
#     include(${DIL_DIR}/CMakeLists.txt)
#
# Manifest.json's "dil" names the version:
#
#     "dil": "1.0.0"     DIL 1.0.0 as installed under <DIL_HOME>/1.0.0 (dil-install.cmake), installed here
#                        first when it is not: dil/ from the git tag 1.0.0, and its dilc built. The app
#                        then never builds dilc, and links a dil_support built once for every app with
#                        the same flags (<DIL_HOME>/1.0.0/support, dil/cmake/dil_shared_support.cmake).
#     "dil": "1.0"       a selector: the newest 1.0.x.x among this repository's tags and the installed
#                        versions ("1", "1.", "1.*", "1.0.", "1.0.*", "1.0.0", "1.0.0.*" too), resolved
#                        here once, and that version used from then on (DIL_VERSIONS.md has the rules).
#                        A bare "1.0.0" is one too: 1.0.0.N when there is one, else 1.0.0 itself.
#     "dil": "local"     this repository's own dil/, the working tree, built as before.
#     (no "dil")         the same as "local".
#
# DIL_LOCAL=1 in the environment, or -DDIL_LOCAL=ON, builds against the working tree whatever the
# manifest says: for changing DIL and an app together, before the change has a version.
#
# Why before project(): a build script passes a toolchain file of the working tree's
# (dil/cmake/windows-clang-cl.cmake, linux-clang.cmake, ...), and the version's own one must be the one
# project() reads. A toolchain file under any DIL tree -- this repository's dil/ or an installed
# version's -- is swapped for the same file of the chosen one, either way; any other (the NDK's) is left
# alone.
#
# Sets DIL_DIR (the dil/ to include), DIL_USE_VERSION ("local" or the version resolved) and, for a
# version, DIL_USE_SELECTOR (what Manifest.json said) and DIL_USE_ROOT (<DIL_HOME>/<version>).

include("${CMAKE_CURRENT_LIST_DIR}/dil-install.cmake")

set(_dil_use_repo "${CMAKE_CURRENT_LIST_DIR}")
set(DIL_USE_VERSION "local")
set(_dil_use_why "")
set(_dil_use_manifest "${CMAKE_CURRENT_SOURCE_DIR}/Manifest.json")
if(EXISTS "${_dil_use_manifest}")
    file(READ "${_dil_use_manifest}" _dil_use_json)
    # Without the byte order mark an editor may have put first: string(JSON) refuses it.
    file(READ "${_dil_use_manifest}" _dil_use_head LIMIT 3 HEX)
    if(_dil_use_head STREQUAL "efbbbf")
        string(SUBSTRING "${_dil_use_json}" 3 -1 _dil_use_json)
    endif()
    # Not JSON at all is said here, before anything is read from the wrong DIL tree.
    string(JSON _dil_use_type ERROR_VARIABLE _dil_use_err TYPE "${_dil_use_json}")
    if(_dil_use_err OR NOT _dil_use_type STREQUAL "OBJECT")
        message(FATAL_ERROR "${_dil_use_manifest}: not a JSON object (${_dil_use_err})")
    endif()
    string(JSON _dil_use_type ERROR_VARIABLE _dil_use_err TYPE "${_dil_use_json}" dil)
    if(NOT _dil_use_err)
        if(NOT _dil_use_type STREQUAL "STRING")
            message(FATAL_ERROR "Manifest.json: \"dil\" is a version string, \"1.0.0\" or \"1.0.0.1\", a selector "
                                "like \"1.*\", or \"local\"")
        endif()
        string(JSON DIL_USE_VERSION GET "${_dil_use_json}" dil)
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_dil_use_manifest}")
endif()
if(NOT DIL_USE_VERSION STREQUAL "local")
    if(DIL_LOCAL OR (DEFINED ENV{DIL_LOCAL} AND "$ENV{DIL_LOCAL}" AND NOT "$ENV{DIL_LOCAL}" STREQUAL "0"))
        set(_dil_use_why " (DIL_LOCAL; Manifest.json asks for ${DIL_USE_VERSION})")
        set(DIL_USE_VERSION "local")
    else()
        # Resolved here, once: everything below -- the install, DIL_DIR, the toolchain file, the cache
        # clean-up -- works on the version itself, never on the selector.
        set(DIL_USE_SELECTOR "${DIL_USE_VERSION}")
        dil_version_resolve(DIL_USE_VERSION "${DIL_USE_SELECTOR}")
        if(NOT DIL_USE_VERSION STREQUAL DIL_USE_SELECTOR)
            set(_dil_use_why " for Manifest.json's \"${DIL_USE_SELECTOR}\"")
        endif()
    endif()
endif()

# Paths compared as Windows compares them: absolute (a relative one against the build dir, as CMake
# takes a relative -DCMAKE_TOOLCHAIN_FILE), forward slashes, and on Windows without regard to case.
function(_dil_use_norm out path)
    file(TO_CMAKE_PATH "${path}" _p)
    get_filename_component(_p "${_p}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
    if(CMAKE_HOST_WIN32)
        string(TOLOWER "${_p}" _p)
    endif()
    set(${out} "${_p}" PARENT_SCOPE)
endfunction()

# <out> gets <path>'s place inside a DIL tree -- the working tree's dil/ or a version's
# <DIL_HOME>/<x.y.z[.w]>/dil/ -- ("cmake/windows-clang-cl.cmake"), or "" when it is in none.
function(_dil_use_in_tree out path)
    set(${out} "" PARENT_SCOPE)
    _dil_use_norm(_p "${path}")
    _dil_use_norm(_tree "${_dil_use_repo}/dil")
    string(FIND "${_p}" "${_tree}/" _at)
    if(_at EQUAL 0)
        string(LENGTH "${_tree}/" _n)
        string(SUBSTRING "${_p}" ${_n} -1 _rel)
        set(${out} "${_rel}" PARENT_SCOPE)
        return()
    endif()
    # A relative DIL_HOME names no install tree here (it is an error only where a version is used).
    dil_install_home(_h ALLOW_RELATIVE)
    if(NOT _h)
        return()
    endif()
    _dil_use_norm(_home "${_h}")
    string(FIND "${_p}" "${_home}/" _at)
    if(_at EQUAL 0)
        string(LENGTH "${_home}/" _n)
        string(SUBSTRING "${_p}" ${_n} -1 _rest)
        if(_rest MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+(\\.[0-9]+)?/dil/(.+)$")
            set(${out} "${CMAKE_MATCH_2}" PARENT_SCOPE)
        endif()
    endif()
endfunction()

if(DIL_USE_VERSION STREQUAL "local")
    set(DIL_DIR "${_dil_use_repo}/dil")
    set(DIL_USE_ROOT "")
    message(STATUS "DIL: the working tree's dil/${_dil_use_why}")
else()
    dil_install_ensure("${DIL_USE_VERSION}" DIL_USE_ROOT)
    set(DIL_DIR "${DIL_USE_ROOT}/dil")
    # The version's own manifest reader reads Manifest.json again, "dil" included. One from before
    # selectors (it has no DIL_MANIFEST_DIL_SELECTORS) takes only an exact x.y.z there and would refuse
    # "1" with a message about something else: said here instead.
    if(NOT DIL_USE_VERSION STREQUAL DIL_USE_SELECTOR)
        file(STRINGS "${DIL_DIR}/cmake/dil_manifest.cmake" _dil_use_sel REGEX "^set\\(DIL_MANIFEST_DIL_SELECTORS ON\\)")
        if(NOT _dil_use_sel)
            message(FATAL_ERROR "Manifest.json's \"dil\": \"${DIL_USE_SELECTOR}\" picks DIL ${DIL_USE_VERSION} "
                                "(${DIL_USE_ROOT}), whose own manifest reader is from before version selectors and "
                                "takes only that exact version. Write \"dil\": \"${DIL_USE_VERSION}\" -- or, if the "
                                "tag ${DIL_USE_VERSION} has since moved to a commit that has them, install it again: "
                                "dil-install.ps1 ${DIL_USE_VERSION} -Force (dil-install.sh ${DIL_USE_VERSION} --force).")
        endif()
    endif()
    # A version removed or reinstalled under this build dir: CMake runs again rather than linking what
    # is no longer there.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${DIL_USE_ROOT}/installed.txt")
    # The version's dilc, built when it was installed; the shared dil_support (built here when this
    # app's flags are new to the version). Every installed version can: dil-install refuses a tag from
    # before both existed.
    set(DIL_PREBUILT_DILC ON)
    # The face tools/dil-v3/pull-font.ps1 leaves for the preview lives in this repository's build/.
    set(DIL_PREVIEW_FONT_FALLBACK "${_dil_use_repo}/build/preview/Roboto-Regular.ttf")
    set(DIL_SHARED_SUPPORT_DIR "${DIL_USE_ROOT}/support")
    set(DIL_SHARED_SUPPORT_BUILD ON)
    message(STATUS "DIL: ${DIL_USE_VERSION}${_dil_use_why} (${DIL_USE_ROOT})")
endif()

# The chosen tree's toolchain file in place of another DIL tree's: the working tree's (what the build
# scripts pass) for a version, a version's for the working tree or another version (what the cache
# holds after a configure on a version: CMake writes the toolchain file it read back into the cache,
# and a reconfigure that Manifest.json's change set off passes nothing else). Any other toolchain file
# (the NDK's) is left alone.
if(CMAKE_TOOLCHAIN_FILE)
    _dil_use_in_tree(_dil_use_rel "${CMAKE_TOOLCHAIN_FILE}")
    if(_dil_use_rel)
        # The file's own spelling: _dil_use_in_tree's is lower case on Windows.
        file(TO_CMAKE_PATH "${CMAKE_TOOLCHAIN_FILE}" _dil_use_tc)
        get_filename_component(_dil_use_tc "${_dil_use_tc}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
        string(LENGTH "${_dil_use_tc}" _dil_use_n)
        string(LENGTH "${_dil_use_rel}" _dil_use_m)
        math(EXPR _dil_use_n "${_dil_use_n} - ${_dil_use_m}")
        string(SUBSTRING "${_dil_use_tc}" ${_dil_use_n} -1 _dil_use_rel)
        if(NOT EXISTS "${DIL_DIR}/${_dil_use_rel}")
            message(FATAL_ERROR "DIL ${DIL_USE_VERSION} has no ${_dil_use_rel}, the toolchain file this build "
                                "was given (${CMAKE_TOOLCHAIN_FILE})")
        endif()
        set(CMAKE_TOOLCHAIN_FILE "${DIL_DIR}/${_dil_use_rel}")
    endif()
endif()

# A build dir that used another DIL before (or, made before dil-use.cmake existed, the working tree's
# without saying so). Two things there would go on naming the other tree, each checked as it stands
# rather than from a note of the last configure, which a configure that failed half way would have left
# wrong:
#
#   - what CMake found out about the platform on the first configure includes the toolchain file it read
#     then, by path, and goes on including that one: it goes, and CMake finds it all out again with this
#     tree's toolchain file;
#   - the paths DIL's CMake keeps in the cache (third_party dirs and the like) into a DIL tree that is
#     not this one -- the working tree's dil/ or a version's <DIL_HOME>/<x.y.z[.w]>/dil/ -- are dropped, and
#     set again from this one.
set(_dil_use_system "${CMAKE_BINARY_DIR}/CMakeFiles/${CMAKE_VERSION}/CMakeSystem.cmake")
if(EXISTS "${_dil_use_system}")
    file(STRINGS "${_dil_use_system}" _dil_use_had REGEX "^include\\(")
    set(_dil_use_want "")
    if(CMAKE_TOOLCHAIN_FILE)
        _dil_use_norm(_dil_use_want "${CMAKE_TOOLCHAIN_FILE}")
    endif()
    if(_dil_use_had MATCHES "^include\\(\"([^\"]*)\"\\)")
        _dil_use_norm(_dil_use_had "${CMAKE_MATCH_1}")
    else()
        set(_dil_use_had "")
    endif()
    if(NOT _dil_use_had STREQUAL _dil_use_want)
        file(REMOVE_RECURSE "${CMAKE_BINARY_DIR}/CMakeFiles/${CMAKE_VERSION}")
        message(STATUS "DIL: this build dir was made with ${_dil_use_had}; the platform is looked at again "
                       "with ${_dil_use_want}")
    endif()
endif()
_dil_use_norm(_dil_use_here_dir "${DIL_DIR}")
get_cmake_property(_dil_use_cached CACHE_VARIABLES)
foreach(_dil_use_v IN LISTS _dil_use_cached)
    get_property(_dil_use_t CACHE "${_dil_use_v}" PROPERTY TYPE)
    if(_dil_use_t STREQUAL "INTERNAL" OR _dil_use_v MATCHES "^CMAKE_")
        continue()
    endif()
    get_property(_dil_use_x CACHE "${_dil_use_v}" PROPERTY VALUE)
    if(NOT _dil_use_x MATCHES "[/\\\\]")
        continue()   # not a path
    endif()
    _dil_use_in_tree(_dil_use_rel "${_dil_use_x}")
    _dil_use_norm(_dil_use_xn "${_dil_use_x}")
    string(FIND "${_dil_use_xn}/" "${_dil_use_here_dir}/" _dil_use_here)
    if(_dil_use_rel AND NOT _dil_use_here EQUAL 0)
        unset(${_dil_use_v} CACHE)
        message(STATUS "DIL: ${_dil_use_v} named another DIL tree (${_dil_use_x}); set again from this one")
    endif()
endforeach()
