# dil_variants.cmake -- one project, several builds (build.ps1 -Variant <name>,
# build.sh --variant <name>; DIL_APP_VARIANT in here).
#
# A project lists its variants before it calls dil_app():
#
#     set(DIL_APP_VARIANTS ${DIL_STYLES})       # or: set(DIL_APP_VARIANTS lite full)
#
# build.ps1 -Variant all / build.sh --variant all read that line and build each
# variant in turn, and dil_app() refuses a variant the list does not name. A
# project with no list takes any -Variant, as before the list existed.
#
# Each platform's manifest may be written per variant -- AndroidManifest.<v>.xml,
# WindowsManifest.<v>.json, LinuxManifest.<v>.json, MacManifest.<v>.json,
# IosManifest.<v>.json -- and is then used as it is. A variant without its own
# falls back to the plain one, with the variant added to the identity so the
# variants install side by side: the id (and bundle_id) gets ".<v>" (Windows:
# "-<v>", the exe's name), the Android package ".<v>", and the name " (<v>)".

# Refuses a variant the project's DIL_APP_VARIANTS does not list, naming them.
function(dil_variant_check)
    if(NOT DIL_APP_VARIANT OR NOT DEFINED DIL_APP_VARIANTS)
        return()
    endif()
    if(NOT DIL_APP_VARIANT IN_LIST DIL_APP_VARIANTS)
        string(REPLACE ";" ", " _all "${DIL_APP_VARIANTS}")
        message(FATAL_ERROR "dil_app(): no variant \"${DIL_APP_VARIANT}\"; this project's variants are ${_all}")
    endif()
    message(STATUS "DIL: variant ${DIL_APP_VARIANT} (of ${DIL_APP_VARIANTS})")
endfunction()

# The manifest a platform reads: <stem>.<variant><ext> when the project has one,
# else <stem><ext>. <out_leaf> is its file name, <out_suffix> is TRUE when the
# identity read from it must take the variant (the fallback).
function(dil_variant_manifest out_leaf out_suffix stem ext)
    set(_suffix FALSE)
    set(_leaf "${stem}${ext}")
    if(DIL_APP_VARIANT)
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${stem}.${DIL_APP_VARIANT}${ext}")
            set(_leaf "${stem}.${DIL_APP_VARIANT}${ext}")
        else()
            set(_suffix TRUE)
        endif()
    endif()
    set(${out_leaf} "${_leaf}" PARENT_SCOPE)
    set(${out_suffix} ${_suffix} PARENT_SCOPE)
endfunction()

# The variant as an identifier segment: letters, digits and '_' (a Java package
# part), never starting with a digit. build.ps1/build.sh make the same one.
function(dil_variant_segment out)
    string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _s "${DIL_APP_VARIANT}")
    if(_s MATCHES "^[0-9]")
        set(_s "v${_s}")
    endif()
    set(${out} "${_s}" PARENT_SCOPE)
endfunction()

# The variant as a reverse-DNS label (bundle ids, desktop ids): letters, digits
# and '-'.
function(dil_variant_label out)
    string(REGEX REPLACE "[^A-Za-z0-9-]" "-" _s "${DIL_APP_VARIANT}")
    set(${out} "${_s}" PARENT_SCOPE)
endfunction()

# The Android package of this build: the one in AndroidManifest.<v>.xml, or the
# plain manifest's with ".<segment>" added. "" when there is no manifest.
function(dil_variant_android_package out)
    dil_variant_manifest(_leaf _suffix "AndroidManifest" ".xml")
    set(_pkg "")
    set(_mf "${CMAKE_CURRENT_SOURCE_DIR}/${_leaf}")
    if(EXISTS "${_mf}")
        file(READ "${_mf}" _mx)
        if(_mx MATCHES "package=\"([^\"]+)\"")
            set(_pkg "${CMAKE_MATCH_1}")
        endif()
    endif()
    if(_pkg AND _suffix)
        dil_variant_segment(_seg)
        set(_pkg "${_pkg}.${_seg}")
    endif()
    set(${out} "${_pkg}" PARENT_SCOPE)
endfunction()
