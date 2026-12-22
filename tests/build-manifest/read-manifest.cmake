# read-manifest.cmake -- runs one platform's real manifest reader in CMake's script mode, for
# manifest-test.ps1: no compiler, no generator.
#
#     cmake -DREPO=<repo> -DREADERS=<file> -DAPP=<project dir> -DPLATFORM=<android|windows|linux|macos|ios>
#           [-DVARIANT=<v>] [-DCHECK_PLATFORM=1] -DOUT=<file> -P read-manifest.cmake
#
# READERS is every top-level function() of dil/cmake/dil_{windows,linux,macos,ios}.cmake, cut out by
# manifest-test.ps1 (the files themselves enable languages and set flags when included). OUT gets one
# "NAME=value" line per variable the reader sets, plus VERSION= and VERSION_CODE= (dil_manifest_version()
# over the merged manifest); OUT.json gets the merged manifest.
cmake_minimum_required(VERSION 3.22)
set(CMAKE_CURRENT_SOURCE_DIR "${APP}")
set(DIL_APP_VARIANT "${VARIANT}")
# What the toolchain says when DIL is included: DIL_APP_VERSION follows this platform's own manifest.
if(PLATFORM STREQUAL "android")
    set(ANDROID TRUE)
    set(DIL_PLATFORM "")
else()
    set(DIL_PLATFORM "${PLATFORM}")
endif()
include("${REPO}/dil/cmake/dil_variants.cmake")
include("${REPO}/dil/cmake/dil_manifest.cmake")
include("${READERS}")

if(CHECK_PLATFORM)
    dil_manifest_check_platform(${PLATFORM})
endif()

set(_prefix "")
if(PLATFORM STREQUAL "windows")
    _dil_read_windows_manifest()
    set(_prefix DILWIN)
elseif(PLATFORM STREQUAL "linux")
    _dil_read_linux_manifest()
    set(_prefix DILLX)
elseif(PLATFORM STREQUAL "macos")
    _dil_read_macos_manifest()
    set(_prefix DILMAC)
elseif(PLATFORM STREQUAL "ios")
    _dil_read_ios_manifest()
    set(_prefix DILIOS)
endif()

set(_json "${DIL_APP_MANIFEST}")
if(_prefix)
    set(_json "${${_prefix}_JSON}")
endif()
set(ARG_VERSION_NAME "")
set(ARG_VERSION_CODE "")
dil_manifest_version(ARG_VERSION_NAME ARG_VERSION_CODE "${_json}")

set(_text "APP_VERSION=${DIL_APP_VERSION}\nAPP_VERSION_CODE=${DIL_APP_VERSION_CODE}\n")
string(APPEND _text "VERSION=${ARG_VERSION_NAME}\nVERSION_CODE=${ARG_VERSION_CODE}\n")
if(_prefix)
    get_cmake_property(_vars VARIABLES)
    foreach(_v IN LISTS _vars)
        if(_v MATCHES "^${_prefix}_(.+)$" AND NOT CMAKE_MATCH_1 STREQUAL "JSON")
            string(APPEND _text "${CMAKE_MATCH_1}=${${_v}}\n")
        endif()
    endforeach()
endif()
file(WRITE "${OUT}" "${_text}")
if(_json)
    file(WRITE "${OUT}.json" "${_json}")
else()
    file(WRITE "${OUT}.json" "{}")
endif()
