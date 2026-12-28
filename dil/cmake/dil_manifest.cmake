# dil_manifest.cmake -- the app's central manifest, Manifest.json, beside its CMakeLists.txt.
#
# What every platform says the same way lives in Manifest.json: the version, the name, the id, the
# description, the icon, the window sizes, the platforms the app builds for. Each platform's own manifest
# (WindowsManifest.json, LinuxManifest.json, MacManifest.json, IosManifest.json, AndroidManifest.json -- and
# AndroidManifest.xml's android:label, which wins over both names) is read on top of it: a key the platform file has replaces the central one, whole (no deep
# merge: a platform's "usage" or "file_associations" replaces the central list, it does not add to it).
#
#     {
#         "version": "1.2.0",                       // versionName, CFBundleShortVersionString, VERSIONINFO, ...
#         "version_code": 10200,                    // optional; else dil_version_code() of "version"
#         "platforms": ["android", "windows", "linux", "macos", "ios"],
#         "name": "My App",
#         "id": "org.example.myapp",                // WindowsManifest.json usually overrides it (the exe name)
#         "description": "What it does",
#         "icon": "res/mipmap-xxxhdpi/ic_launcher.png",
#         "single_instance": true,                  // desktop
#         "elevated": true,                         // Windows: the exe asks for administrator (UAC)
#         "min_size": [320, 480], "default_size": [420, 860],   // desktop
#         "file_associations": [...]
#     }
#
# A platform that does not use a central key (iOS and the window sizes, Android and nearly all of them)
# leaves it alone. "platforms" is what tools/*/build-all-* build an app for, and dil_app() refuses a
# platform it does not list. With a Manifest.json a platform's own file is optional: the central one is
# enough when the platform needs nothing more. docs: dil/README.md, "The Manifest.json reference".
#
# Android's own file is AndroidManifest.json, beside the AndroidManifest.xml the APK is linked from (which
# stays required). It may override any central key but "dil" and "platforms", and adds one of its own:
#
#     { "abis": ["arm64-v8a", "armeabi-v7a"] }      // the ABIs the APK and the bundle carry; the first is
#                                                   // the main lane. Without it: arm64-v8a.
#
# build.ps1 / build.sh read "abis" (and the name, for the label) before they configure a lane; -Abi / --abi
# on the command line replaces the list. dil_manifest_android() below checks the file and gives the version.

# dil_version_code(<out-var> <"major.minor.patch">): the versionCode DIL derives from
# a dotted name -- major*10000 + minor*100 + patch, so 0.2.0 is 200, 1.4.12 is
# 10412 and 1.0 (no patch: 1.0.0) is 10000 -- for an app that names only a
# version. Anything that is not two or three dotted integers (minor and patch
# under 100) is an error: give the code explicitly (Manifest.json's
# version_code, or VERSION_CODE).
function(dil_version_code out name)
    # The dots escaped twice: once for CMake's string literal, once for its
    # regex engine -- a single backslash left `.` matching any character, so
    # "1x2y3" passed as a version.
    if(NOT name MATCHES "^([0-9]+)\\.([0-9]+)(\\.([0-9]+))?$")
        message(FATAL_ERROR "dil_version_code: '${name}' is not major.minor[.patch]; "
                            "give the code explicitly (Manifest.json's version_code, or VERSION_CODE)")
    endif()
    set(_patch 0)
    # Quoted: with no patch CMAKE_MATCH_4 is not defined, and if() would compare its name.
    if(NOT "${CMAKE_MATCH_4}" STREQUAL "")
        set(_patch ${CMAKE_MATCH_4})
    endif()
    if(CMAKE_MATCH_2 GREATER 99 OR _patch GREATER 99)
        message(FATAL_ERROR "dil_version_code: minor and patch of '${name}' must be under 100")
    endif()
    math(EXPR _code "${CMAKE_MATCH_1} * 10000 + ${CMAKE_MATCH_2} * 100 + ${_patch}")
    set(${out} ${_code} PARENT_SCOPE)
endfunction()

# The keys Manifest.json may hold, and the platforms "platforms" may name.
# "dil" is the DIL version the app builds against, read by dil-use.cmake (the repo root) before project():
# "1.0.0", a selector like "1.*" (DIL_VERSIONS.md), or "local" for the working tree. Central only: a
# platform file cannot name another DIL.
set(DIL_MANIFEST_DIL_SELECTORS ON)
set(DIL_MANIFEST_KEYS version version_code platforms name id description icon single_instance elevated
                      min_size default_size file_associations dil)
set(DIL_MANIFEST_PLATFORMS android windows linux macos ios)
# AndroidManifest.json: the central keys a platform may override, and "abis".
set(DIL_MANIFEST_ANDROID_KEYS name id description icon single_instance elevated min_size default_size
                              file_associations abis)
set(DIL_MANIFEST_ANDROID_ABIS arm64-v8a armeabi-v7a x86_64)

# The JSON text of <json>[<key>], ready for string(JSON SET): strings quoted and escaped, booleans as
# true/false (string(JSON GET) gives them back as ON/OFF).
function(_dil_manifest_json_text out json key)
    string(JSON _t TYPE "${json}" "${key}")
    string(JSON _v GET "${json}" "${key}")
    if(_t STREQUAL "STRING")
        string(REPLACE "\\" "\\\\" _v "${_v}")
        string(REPLACE "\"" "\\\"" _v "${_v}")
        string(REPLACE "\n" "\\n" _v "${_v}")
        string(REPLACE "\r" "\\r" _v "${_v}")
        string(REPLACE "\t" "\\t" _v "${_v}")
        # Any other control character (\b, \f, \u0001...) as \u00XX: string(JSON SET) refuses it raw.
        foreach(_c RANGE 1 31)
            if(_c EQUAL 9 OR _c EQUAL 10 OR _c EQUAL 13)
                continue()
            endif()
            string(ASCII ${_c} _ch)
            string(FIND "${_v}" "${_ch}" _at)
            if(_at GREATER -1)
                math(EXPR _hi "${_c} / 16")
                math(EXPR _lo "${_c} % 16")
                string(SUBSTRING "0123456789abcdef" ${_lo} 1 _lo)
                string(REPLACE "${_ch}" "\\u00${_hi}${_lo}" _v "${_v}")
            endif()
        endforeach()
        set(_v "\"${_v}\"")
    elseif(_t STREQUAL "BOOLEAN")
        if(_v)
            set(_v "true")
        else()
            set(_v "false")
        endif()
    elseif(_t STREQUAL "NULL")
        set(_v "null")
    endif()
    set(${out} "${_v}" PARENT_SCOPE)
endfunction()

# A manifest file's text, without the UTF-8 byte order mark an editor (or Windows PowerShell's
# Set-Content -Encoding UTF8) may have put first: string(JSON) refuses it.
function(_dil_manifest_file out path)
    file(READ "${path}" _text)
    file(READ "${path}" _head LIMIT 3 HEX)
    if(_head STREQUAL "efbbbf")
        string(SUBSTRING "${_text}" 3 -1 _text)
    endif()
    set(${out} "${_text}" PARENT_SCOPE)
endfunction()

# Reads a manifest file into <out>, checking it is a JSON object whose keys are all in the list after
# <leaf>. Errors name <leaf>.
function(_dil_manifest_read_checked out path leaf)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    _dil_manifest_file(_json "${path}")
    string(JSON _type ERROR_VARIABLE _err TYPE "${_json}")
    if(_err OR NOT _type STREQUAL "OBJECT")
        message(FATAL_ERROR "${leaf}: not a JSON object (${_err})")
    endif()
    string(JSON _count LENGTH "${_json}")
    if(_count GREATER 0)
        math(EXPR _last "${_count} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _key MEMBER "${_json}" ${_i})
            if(NOT _key IN_LIST ARGN)
                string(REPLACE ";" " " _all "${ARGN}")
                message(FATAL_ERROR "${leaf}: unknown key \"${_key}\"; the keys are ${_all}")
            endif()
        endforeach()
    endif()
    set(${out} "${_json}" PARENT_SCOPE)
endfunction()

# Checks the version keys of <json> (Manifest.json, or a platform file that overrides them).
function(_dil_manifest_check_version json leaf)
    string(JSON _v ERROR_VARIABLE _err GET "${json}" version)
    if(NOT _err AND NOT _v MATCHES "^[0-9]+\\.[0-9]+(\\.[0-9]+)?$")
        message(FATAL_ERROR "${leaf}: version \"${_v}\" is \"major.minor\" or \"major.minor.patch\"")
    endif()
    string(JSON _c ERROR_VARIABLE _err GET "${json}" version_code)
    if(NOT _err AND (NOT _c MATCHES "^[0-9]+$" OR _c LESS 1 OR _c GREATER 2100000000))
        message(FATAL_ERROR "${leaf}: version_code is a whole number from 1 to 2100000000")
    endif()
endfunction()

# Reads <dir>/Manifest.json into <out> ("" when there is none) and checks it.
function(dil_manifest_central out dir)
    set(_path "${dir}/Manifest.json")
    if(NOT EXISTS "${_path}")
        set(${out} "" PARENT_SCOPE)
        return()
    endif()
    _dil_manifest_read_checked(_json "${_path}" "Manifest.json" ${DIL_MANIFEST_KEYS})
    _dil_manifest_check_version("${_json}" "Manifest.json")
    string(JSON _d ERROR_VARIABLE _err GET "${_json}" dil)
    # A version (major.minor.patch.build) or a selector ("1", "1.", "1.*",
    # "1.2", "1.2.3.*", ...), no leading zeros: what dil-install.cmake's
    # dil_version_selector takes (this file is read without that one, so the
    # pattern is written again). dil-use.cmake has already resolved it to a
    # version, so only its form is checked here. dil-use.cmake looks for the
    # line below before handing a selector to an installed version's copy of
    # this file: one from before it refused anything but x.y.z.
    set(_n "(0|[1-9][0-9]*)")
    if(NOT _err AND NOT _d STREQUAL "local" AND NOT _d MATCHES "^${_n}\\.${_n}\\.${_n}\\.${_n}$"
       AND NOT _d MATCHES "^${_n}(\\.${_n})?(\\.${_n})?(\\.|\\.\\*)?$")
        message(FATAL_ERROR "Manifest.json: dil \"${_d}\" is a DIL version, \"1.0.0\" or \"1.0.0.1\", a selector "
                            "like \"1\", \"1.2.*\" or \"1.2.3.\", or \"local\" (DIL_VERSIONS.md)")
    endif()
    string(JSON _t ERROR_VARIABLE _err TYPE "${_json}" platforms)
    if(NOT _err)
        if(NOT _t STREQUAL "ARRAY")
            message(FATAL_ERROR "Manifest.json: platforms is a list, [\"android\", \"windows\", ...]")
        endif()
        string(JSON _n LENGTH "${_json}" platforms)
        if(_n GREATER 0)
            math(EXPR _last "${_n} - 1")
            foreach(_i RANGE ${_last})
                string(JSON _p GET "${_json}" platforms ${_i})
                if(NOT _p IN_LIST DIL_MANIFEST_PLATFORMS)
                    string(REPLACE ";" ", " _all "${DIL_MANIFEST_PLATFORMS}")
                    message(FATAL_ERROR "Manifest.json: platforms[${_i}] \"${_p}\": the platforms are ${_all}")
                endif()
            endforeach()
        endif()
    endif()
    set(${out} "${_json}" PARENT_SCOPE)
endfunction()

# dil_manifest_merge(<out_json> <out_found> <out_leaf> <out_suffix> <stem> <platform keys>...)
#
# The manifest a platform reads: Manifest.json, with <stem>[.<variant>].json's keys over it. The platform
# file's keys are checked against <platform keys> (version and version_code are always allowed: a platform
# may ship another version). <out_found> is FALSE when there is neither file; <out_leaf> names what was read,
# for messages; <out_suffix> is dil_variant_manifest()'s: TRUE when a variant took the plain platform file
# (or none) and its identity must take the variant.
function(dil_manifest_merge out_json out_found out_leaf out_suffix stem)
    dil_variant_manifest(_leaf _suffix "${stem}" ".json")
    set(_path "${CMAKE_CURRENT_SOURCE_DIR}/${_leaf}")
    set(_json "{}")
    set(_found FALSE)
    set(_what "")
    if(DIL_APP_MANIFEST)
        set(_json "${DIL_APP_MANIFEST}")
        set(_found TRUE)
        set(_what "Manifest.json")
    endif()
    if(EXISTS "${_path}")
        _dil_manifest_read_checked(_own "${_path}" "${_leaf}" ${ARGN} version version_code)
        _dil_manifest_check_version("${_own}" "${_leaf}")
        string(JSON _count LENGTH "${_own}")
        if(_count GREATER 0)
            math(EXPR _last "${_count} - 1")
            foreach(_i RANGE ${_last})
                string(JSON _key MEMBER "${_own}" ${_i})
                _dil_manifest_json_text(_v "${_own}" "${_key}")
                string(JSON _json SET "${_json}" "${_key}" "${_v}")
            endforeach()
        endif()
        if(_what)
            set(_what "${_what} + ${_leaf}")
        else()
            set(_what "${_leaf}")
        endif()
        set(_found TRUE)
    endif()
    if(NOT _what)
        set(_what "${_leaf}")
    endif()
    set(${out_json} "${_json}" PARENT_SCOPE)
    set(${out_found} ${_found} PARENT_SCOPE)
    set(${out_leaf} "${_what}" PARENT_SCOPE)
    set(${out_suffix} ${_suffix} PARENT_SCOPE)
endfunction()

# dil_manifest_android(<out_json>)
#
# Android's manifest: Manifest.json with AndroidManifest[.<variant>].json's keys over it ("" when the project
# has neither), the platform file's keys and its "abis" checked. Which lanes are built is build.ps1's and
# build.sh's business (they read "abis" before any lane configures); here it is only refused when malformed.
function(dil_manifest_android out_json)
    dil_manifest_merge(_json _found _leaf _suffix "AndroidManifest" ${DIL_MANIFEST_ANDROID_KEYS})
    if(NOT _found)
        set(${out_json} "" PARENT_SCOPE)
        return()
    endif()
    string(JSON _t ERROR_VARIABLE _err TYPE "${_json}" abis)
    if(NOT _err)
        string(REPLACE ";" ", " _all "${DIL_MANIFEST_ANDROID_ABIS}")
        set(_why "AndroidManifest.json: abis is a list of one or more of ${_all}, each once; the first is the main lane")
        if(NOT _t STREQUAL "ARRAY")
            message(FATAL_ERROR "${_why}")
        endif()
        string(JSON _n LENGTH "${_json}" abis)
        if(_n LESS 1)
            message(FATAL_ERROR "${_why}")
        endif()
        math(EXPR _last "${_n} - 1")
        set(_seen "")
        foreach(_i RANGE ${_last})
            string(JSON _a GET "${_json}" abis ${_i})
            if(NOT _a IN_LIST DIL_MANIFEST_ANDROID_ABIS OR _a IN_LIST _seen)
                message(FATAL_ERROR "${_why}")
            endif()
            list(APPEND _seen "${_a}")
        endforeach()
    endif()
    set(${out_json} "${_json}" PARENT_SCOPE)
endfunction()

# dil_manifest_version(<name_var> <code_var> <json>)
#
# The version a build ships: what dil_app() was given (VERSION_NAME / VERSION_CODE), else <json>'s
# "version" / "version_code" (the merged manifest), else project(... VERSION), else 0.0.0. A missing code
# is dil_version_code() of the name. Sets both variables in the caller's scope.
function(dil_manifest_version name_var code_var json)
    set(_name "${${name_var}}")
    set(_code "${${code_var}}")
    if(NOT _name AND json)
        string(JSON _v ERROR_VARIABLE _err GET "${json}" version)
        if(NOT _err)
            set(_name "${_v}")
            if(NOT _code)
                string(JSON _c ERROR_VARIABLE _err GET "${json}" version_code)
                if(NOT _err)
                    set(_code "${_c}")
                endif()
            endif()
        endif()
    endif()
    if(NOT _name AND PROJECT_VERSION)
        set(_name "${PROJECT_VERSION}")
    endif()
    # An app with a Manifest.json and no version anywhere is 1.0; a project without one keeps 0.0.0.
    if(NOT _name AND DIL_APP_MANIFEST)
        set(_name "1.0")
    endif()
    if(NOT _name)
        set(_name "0.0.0")
    endif()
    if(NOT _code)
        dil_version_code(_code "${_name}")
    endif()
    set(${name_var} "${_name}" PARENT_SCOPE)
    set(${code_var} "${_code}" PARENT_SCOPE)
endfunction()

# Refuses to build for a platform Manifest.json's "platforms" does not list. <platform> is one of
# DIL_MANIFEST_PLATFORMS. No Manifest.json, or no "platforms" in it, builds anywhere.
function(dil_manifest_check_platform platform)
    if(NOT DIL_APP_MANIFEST)
        return()
    endif()
    string(JSON _n ERROR_VARIABLE _err LENGTH "${DIL_APP_MANIFEST}" platforms)
    if(_err)
        return()
    endif()
    set(_list "")
    if(_n GREATER 0)
        math(EXPR _last "${_n} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _p GET "${DIL_APP_MANIFEST}" platforms ${_i})
            list(APPEND _list "${_p}")
        endforeach()
    endif()
    if(NOT platform IN_LIST _list)
        string(REPLACE ";" ", " _all "${_list}")
        message(FATAL_ERROR "dil_app(): ${CMAKE_CURRENT_SOURCE_DIR}/Manifest.json builds this app for ${_all}, "
                            "not ${platform}; add \"${platform}\" to its \"platforms\" to build it here")
    endif()
endfunction()

# The project's Manifest.json, read once when DIL is included (the app's CMakeLists.txt includes DIL right
# after project()): DIL_APP_MANIFEST is its text ("" without one), DIL_APP_VERSION / DIL_APP_VERSION_CODE the
# version this build ships, for the app's own generated headers -- the same one dil_app() puts in the
# package: Manifest.json's, or this platform's own manifest's "version" / "version_code" when it has them
# (the file is only read for those here; dil_app() checks the rest), else 1.0.
dil_manifest_central(DIL_APP_MANIFEST "${CMAKE_CURRENT_SOURCE_DIR}")
set(DIL_APP_VERSION "")
set(DIL_APP_VERSION_CODE "")
if(DIL_APP_MANIFEST)
    string(JSON _dil_mf_v ERROR_VARIABLE _dil_mf_err GET "${DIL_APP_MANIFEST}" version)
    if(NOT _dil_mf_err AND PROJECT_VERSION AND NOT PROJECT_VERSION VERSION_EQUAL _dil_mf_v)
        message(FATAL_ERROR "${CMAKE_CURRENT_SOURCE_DIR}: project(VERSION ${PROJECT_VERSION}) and Manifest.json's "
                            "version \"${_dil_mf_v}\" disagree; keep the version in Manifest.json only")
    endif()
    set(_dil_mf_json "${DIL_APP_MANIFEST}")
    set(_dil_mf_stem "")
    if(ANDROID)
        set(_dil_mf_stem AndroidManifest)
    elseif(DIL_PLATFORM STREQUAL "windows" OR (WIN32 AND NOT DIL_PLATFORM))
        set(_dil_mf_stem WindowsManifest)
    elseif(DIL_PLATFORM STREQUAL "linux")
        set(_dil_mf_stem LinuxManifest)
    elseif(DIL_PLATFORM STREQUAL "macos")
        set(_dil_mf_stem MacManifest)
    elseif(DIL_PLATFORM STREQUAL "ios")
        set(_dil_mf_stem IosManifest)
    endif()
    if(_dil_mf_stem)
        dil_variant_manifest(_dil_mf_leaf _dil_mf_sfx "${_dil_mf_stem}" ".json")
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_dil_mf_leaf}")
            _dil_manifest_file(_dil_mf_own "${CMAKE_CURRENT_SOURCE_DIR}/${_dil_mf_leaf}")
            foreach(_dil_mf_k version version_code)
                string(JSON _dil_mf_t ERROR_VARIABLE _dil_mf_err TYPE "${_dil_mf_own}" ${_dil_mf_k})
                if(NOT _dil_mf_err)
                    _dil_manifest_json_text(_dil_mf_x "${_dil_mf_own}" ${_dil_mf_k})
                    string(JSON _dil_mf_json SET "${_dil_mf_json}" ${_dil_mf_k} "${_dil_mf_x}")
                endif()
            endforeach()
        endif()
    endif()
    set(DIL_APP_VERSION "")
    set(DIL_APP_VERSION_CODE "")
    dil_manifest_version(DIL_APP_VERSION DIL_APP_VERSION_CODE "${_dil_mf_json}")
endif()
