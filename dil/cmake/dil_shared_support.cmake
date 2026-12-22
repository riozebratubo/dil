# dil_support built once for many projects (tests\dil-test.ps1, 2026-10-30;
# apps on an installed DIL version, 2026-11-10).
#
# Every project builds its own dil_support -- some two hundred files -- from
# the definitions, options and include dirs of the target that first asked for
# it (_dil_define_support). Two dozen test projects did it, with only six
# different sets of flags between them. With DIL_SHARED_SUPPORT_DIR set, the
# finished dil_support is described in a recipe under
# <DIL_SHARED_SUPPORT_DIR>/<key>/, <key> a hash of all of it, and the target
# keeps its usage requirements -- include dirs, link libraries, cxx_std_17 --
# but compiles one empty file and links <key>/lib/<config>/dil_support.lib
# instead of its own objects. dil/cmake/shared_support builds that library from
# the recipe. Two users:
#
#   - tests\harness\cmake-suite.ps1 sets DIL_SHARED_SUPPORT_DIR=build\dt-support
#     and runs the builder itself, one project at a time per key, before
#     building the suite.
#   - dil-use.cmake (the repo root), for an app that names an installed DIL
#     version in its Manifest.json, sets it to <DIL_HOME>/<version>/support and
#     DIL_SHARED_SUPPORT_BUILD=ON: the first app of a key builds the library
#     right here, at its configure, under a lock; every later app with the same
#     flags (and every rebuild of the same app from an empty build dir) links
#     it. An installed version's sources never change, so a key built once
#     stays built.
#
# A dil_support tied to its own build dir is left alone and built as before:
# generated sources or include dirs under CMAKE_BINARY_DIR (Direct3D 11's
# shaders, IMAGE_HEIC's dex), or a $<TARGET_...> expression the recipe could
# not carry. With DIL_SHARED_SUPPORT_BUILD the usual ones are taken out of it
# instead (_dil_share_support_detach): a generated source, or one that waits on
# a generated header, is compiled in the app with dil_support's flags, and the
# app's own include dirs, which nothing of DIL includes, are dropped.

set(DIL_SHARED_SUPPORT_DIR "" CACHE PATH
    "Where projects share dil_support builds (tests\\harness\\cmake-suite.ps1 and dil-use.cmake set it)")
option(DIL_SHARED_SUPPORT_BUILD
    "Build a missing shared dil_support at configure time (dil-use.cmake sets it for an installed DIL)" OFF)

# The target properties that change what dil_support's objects are.
set(_DIL_SS_PROPS COMPILE_DEFINITIONS COMPILE_OPTIONS INCLUDE_DIRECTORIES COMPILE_FEATURES
                  MSVC_RUNTIME_LIBRARY CXX_STANDARD CXX_EXTENSIONS POSITION_INDEPENDENT_CODE
                  INTERPROCEDURAL_OPTIMIZATION)
# ...and the variables.
set(_DIL_SS_VARS CMAKE_GENERATOR CMAKE_GENERATOR_PLATFORM CMAKE_GENERATOR_TOOLSET CMAKE_CXX_COMPILER
                 CMAKE_CXX_COMPILER_VERSION CMAKE_C_COMPILER CMAKE_BUILD_TYPE CMAKE_CONFIGURATION_TYPES
                 CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_RELEASE CMAKE_CXX_FLAGS_DEBUG CMAKE_CXX_FLAGS_RELWITHDEBINFO
                 CMAKE_C_FLAGS CMAKE_C_FLAGS_RELEASE CMAKE_C_FLAGS_DEBUG CMAKE_C_FLAGS_RELWITHDEBINFO)
# ...and those written only when set, so that a recipe without them (a test
# project's: no toolchain file, a multi-config generator) keeps its key. The
# toolchain's are also what the builder is configured with.
set(_DIL_SS_VARS_IF_SET CMAKE_CXX_FLAGS_MINSIZEREL CMAKE_C_FLAGS_MINSIZEREL)
set(_DIL_SS_TOOLCHAIN_VARS CMAKE_TOOLCHAIN_FILE CMAKE_MAKE_PROGRAM
                           ANDROID_ABI ANDROID_PLATFORM ANDROID_STL ANDROID_ARM_MODE ANDROID_ARM_NEON
                           DIL_LLVM_BIN DIL_LINUX_ARCH DIL_LINUX_SYSROOT DIL_MACOS_ARCHS DIL_IOS_SDK DIL_IOS_ARCHS
                           CMAKE_OSX_ARCHITECTURES CMAKE_OSX_DEPLOYMENT_TARGET CMAKE_OSX_SYSROOT)

# TRUE when <path> is <dir> or under it.
function(_dil_ss_under out path dir)
    file(TO_CMAKE_PATH "${path}" _p)
    file(TO_CMAKE_PATH "${dir}" _d)
    string(FIND "${_p}/" "${_d}/" _at)
    if(_at EQUAL 0)
        set(${out} TRUE PARENT_SCOPE)
    else()
        set(${out} FALSE PARENT_SCOPE)
    endif()
endfunction()

# What the targets dil_support links give its sources (dil_opus's include dir,
# say), followed through what those link in turn: the builder has none of them.
function(_dil_ss_link_usage defs_var opts_var incs_var feats_var target)
    set(_defs "")
    set(_opts "")
    set(_incs "")
    set(_feat "")
    get_target_property(_todo ${target} LINK_LIBRARIES)
    if(NOT _todo)
        set(_todo "")
    endif()
    set(_done "")
    while(_todo)
        list(POP_FRONT _todo _t)
        if(_t IN_LIST _done OR NOT TARGET ${_t})
            continue()
        endif()
        list(APPEND _done ${_t})
        get_target_property(_x ${_t} INTERFACE_COMPILE_DEFINITIONS)
        if(_x)
            list(APPEND _defs ${_x})
        endif()
        get_target_property(_x ${_t} INTERFACE_COMPILE_OPTIONS)
        if(_x)
            list(APPEND _opts ${_x})
        endif()
        get_target_property(_x ${_t} INTERFACE_INCLUDE_DIRECTORIES)
        if(_x)
            list(APPEND _incs ${_x})
        endif()
        get_target_property(_x ${_t} INTERFACE_COMPILE_FEATURES)
        if(_x)
            list(APPEND _feat ${_x})
        endif()
        get_target_property(_x ${_t} INTERFACE_LINK_LIBRARIES)
        if(_x)
            list(APPEND _todo ${_x})
        endif()
    endwhile()
    set(${defs_var} "${_defs}" PARENT_SCOPE)
    set(${opts_var} "${_opts}" PARENT_SCOPE)
    set(${incs_var} "${_incs}" PARENT_SCOPE)
    set(${feats_var} "${_feat}" PARENT_SCOPE)
endfunction()

# DIL_SHARED_SUPPORT_BUILD's plan for what ties dil_support to this build dir.
# Nothing is changed here; <srcs_var> gets the sources that stay in the shared
# library, <moved_var> those the app compiles instead (generated here, or
# waiting on a header generated here), <incs_var> dil_support's include dirs
# without the app's own (nothing of DIL includes them) and without the
# generated-header dirs the moved sources take with them (<paired_var>: the
# dirs _dil_define_support listed in DIL_SS_PAIRED_INCLUDES). A build-dir
# include dir of DIL's own that is not one of those stays, and keeps
# dil_support unshared.
function(_dil_share_support_detach consumer srcs_var moved_var incs_var paired_var)
    get_target_property(_srcs dil_support SOURCES)
    get_target_property(_incs dil_support INCLUDE_DIRECTORIES)
    get_target_property(_app_incs ${consumer} INCLUDE_DIRECTORIES)
    get_target_property(_paired_known dil_support DIL_SS_PAIRED_INCLUDES)
    foreach(_v _incs _app_incs _paired_known)
        if(NOT ${_v})
            set(${_v} "")
        endif()
    endforeach()
    set(_kept_incs "")
    set(_paired "")
    foreach(_i IN LISTS _incs)
        _dil_ss_under(_in_bin "${_i}" "${CMAKE_BINARY_DIR}")
        _dil_ss_under(_in_src "${_i}" "${CMAKE_SOURCE_DIR}")
        if((_in_bin OR _in_src) AND _i IN_LIST _app_incs)
            continue()                       # the app's (an app, the app's own dir)
        elseif(_in_bin AND _i IN_LIST _paired_known)
            list(APPEND _paired "${_i}")     # gen/d3d11, gen/mtl: go with the moved sources
        else()
            list(APPEND _kept_incs "${_i}")
        endif()
    endforeach()
    set(_kept "")
    set(_moved "")
    foreach(_s IN LISTS _srcs)
        _dil_ss_under(_gen "${_s}" "${CMAKE_BINARY_DIR}")
        if(NOT _gen)
            get_source_file_property(_od "${_s}" OBJECT_DEPENDS)
            if(_od)
                foreach(_d IN LISTS _od)
                    _dil_ss_under(_x "${_d}" "${CMAKE_BINARY_DIR}")
                    if(_x)
                        set(_gen TRUE)
                    endif()
                endforeach()
            endif()
        endif()
        if(_gen)
            list(APPEND _moved "${_s}")
        else()
            list(APPEND _kept "${_s}")
        endif()
    endforeach()
    set(${srcs_var} "${_kept}" PARENT_SCOPE)
    set(${moved_var} "${_moved}" PARENT_SCOPE)
    set(${incs_var} "${_kept_incs}" PARENT_SCOPE)
    set(${paired_var} "${_paired}" PARENT_SCOPE)
endfunction()

# Builds <dir> (a key's recipe) for this project's configurations, unless done:
# the builder configured with this project's generator, build type and
# toolchain. One configure at a time per key (a lock beside the recipe); one
# that waited finds it built.
function(_dil_share_support_build dir key)
    if(CMAKE_CONFIGURATION_TYPES)
        set(_configs ${CMAKE_CONFIGURATION_TYPES})
    else()
        set(_configs "${CMAKE_BUILD_TYPE}")
    endif()
    set(_lib "${CMAKE_STATIC_LIBRARY_PREFIX}dil_support${CMAKE_STATIC_LIBRARY_SUFFIX}")
    set(_todo "")
    foreach(_c IN LISTS _configs)
        if(NOT EXISTS "${dir}/lib/${_c}/built.ok")
            list(APPEND _todo "${_c}")
        endif()
    endforeach()
    if(NOT _todo)
        return()
    endif()
    file(LOCK "${dir}/build.lock" GUARD FUNCTION TIMEOUT 7200 RESULT_VARIABLE _lr)
    if(_lr)
        message(FATAL_ERROR "DIL: could not lock ${dir}/build.lock (${_lr})")
    endif()
    set(_todo "")
    foreach(_c IN LISTS _configs)
        if(NOT EXISTS "${dir}/lib/${_c}/built.ok")
            list(APPEND _todo "${_c}")
        endif()
    endforeach()
    if(NOT _todo)
        return()   # another configure built it while this one waited
    endif()

    set(_args -S "${DIL_ROOT}/cmake/shared_support" -B "${dir}/build" -G "${CMAKE_GENERATOR}"
              "-DDIL_SS_RECIPE=${dir}/recipe.cmake")
    if(CMAKE_GENERATOR_PLATFORM)
        list(APPEND _args -A "${CMAKE_GENERATOR_PLATFORM}")
    endif()
    if(CMAKE_GENERATOR_TOOLSET)
        list(APPEND _args -T "${CMAKE_GENERATOR_TOOLSET}")
    endif()
    if(NOT CMAKE_CONFIGURATION_TYPES)
        list(APPEND _args "-DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}")
    endif()
    foreach(_v IN LISTS _DIL_SS_TOOLCHAIN_VARS)
        if(NOT "${${_v}}" STREQUAL "")
            file(TO_CMAKE_PATH "${${_v}}" _x)
            string(REPLACE ";" "\\;" _x "${_x}")   # one argument, lists and all (DIL_MACOS_ARCHS)
            list(APPEND _args "-D${_v}=${_x}")
        endif()
    endforeach()
    message(STATUS "DIL: building dil_support ${key} (${_todo}) once for every app with these flags, "
                   "into ${dir} -- a few minutes, this once")
    execute_process(COMMAND "${CMAKE_COMMAND}" ${_args}
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
    file(WRITE "${dir}/build.log" "${_out}")
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "DIL: configuring the shared dil_support ${key} failed:\n${_out}\n(log: ${dir}/build.log)")
    endif()
    foreach(_c IN LISTS _todo)
        execute_process(COMMAND "${CMAKE_COMMAND}" --build "${dir}/build" --config "${_c}"
                        RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
        file(APPEND "${dir}/build.log" "${_out}")
        if(NOT _rc EQUAL 0 OR NOT EXISTS "${dir}/lib/${_c}/${_lib}")
            string(LENGTH "${_out}" _n)
            if(_n GREATER 6000)
                math(EXPR _from "${_n} - 6000")
                string(SUBSTRING "${_out}" ${_from} -1 _out)
            endif()
            message(FATAL_ERROR "DIL: building the shared dil_support ${key} (${_c}) failed:\n...${_out}\n"
                                "(full log: ${dir}/build.log)")
        endif()
        file(WRITE "${dir}/lib/${_c}/built.ok" "${key}\n")
    endforeach()
endfunction()

function(_dil_share_support consumer)
    if(NOT DIL_SHARED_SUPPORT_DIR)
        return()
    endif()
    # Written again below when this one is shared: one left from before must not name a key.
    file(REMOVE "${CMAKE_BINARY_DIR}/dil_shared_support.txt")
    get_target_property(_srcs dil_support SOURCES)
    get_target_property(_deps dil_support MANUALLY_ADDED_DEPENDENCIES)
    get_target_property(_incs dil_support INCLUDE_DIRECTORIES)
    if(NOT _incs)
        set(_incs "")
    endif()
    set(_moved "")
    set(_paired "")
    if(DIL_SHARED_SUPPORT_BUILD AND NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
        # A single-config build with no build type compiles with no configuration's flags, and the
        # library's <config> dir would be empty: build dil_support in the app, as without a version.
        message(STATUS "DIL: dil_support not shared (no CMAKE_BUILD_TYPE; the build scripts give one)")
        return()
    endif()
    if(DIL_SHARED_SUPPORT_BUILD)
        _dil_share_support_detach(${consumer} _srcs _moved _incs _paired)
    elseif(_deps)
        return()   # a generated header it waits on (dil_d3d11_shaders)
    endif()

    # Nothing of the project that wrote it: the projects with the same flags share the key.
    set(_r "# dil_support as the projects with this key build it (dil/cmake/dil_shared_support.cmake).\n")
    string(APPEND _r "set(DIL_SS_LIB [==[${CMAKE_STATIC_LIBRARY_PREFIX}dil_support${CMAKE_STATIC_LIBRARY_SUFFIX}]==])\n")
    # The C compiler and its flags only when there is C to compile: a project
    # that enabled CXX alone has none of them, and its key would differ for nothing.
    set(_has_c FALSE)
    foreach(_s IN LISTS _srcs)
        if(_s MATCHES "\\.c$")
            set(_has_c TRUE)
        endif()
    endforeach()
    foreach(_v IN LISTS _DIL_SS_VARS _DIL_SS_VARS_IF_SET _DIL_SS_TOOLCHAIN_VARS)
        if(_v MATCHES "^CMAKE_C_" AND NOT _has_c)
            continue()
        endif()
        if(NOT _v IN_LIST _DIL_SS_VARS AND "${${_v}}" STREQUAL "")
            continue()
        endif()
        set(_x "${${_v}}")
        if(_v IN_LIST _DIL_SS_TOOLCHAIN_VARS)
            # One spelling: a -D path keeps its backslashes on the first configure only.
            file(TO_CMAKE_PATH "${_x}" _x)
        endif()
        string(APPEND _r "set(DIL_SS_VAR_${_v} [==[${_x}]==])\n")
    endforeach()
    foreach(_p IN LISTS _DIL_SS_PROPS)
        if(_p STREQUAL "INCLUDE_DIRECTORIES")
            set(_x "${_incs}")
        else()
            get_target_property(_x dil_support ${_p})
            if(NOT _x)
                set(_x "")
            endif()
        endif()
        string(APPEND _r "set(DIL_SS_${_p} [==[${_x}]==])\n")
    endforeach()
    _dil_ss_link_usage(_ldefs _lopts _lincs _lfeat dil_support)
    if(_ldefs OR _lopts OR _lincs OR _lfeat)
        string(APPEND _r "set(DIL_SS_IFACE_DEFINITIONS [==[${_ldefs}]==])\n")
        string(APPEND _r "set(DIL_SS_IFACE_OPTIONS [==[${_lopts}]==])\n")
        string(APPEND _r "set(DIL_SS_IFACE_INCLUDES [==[${_lincs}]==])\n")
        string(APPEND _r "set(DIL_SS_IFACE_FEATURES [==[${_lfeat}]==])\n")
    endif()
    string(APPEND _r "set(DIL_SS_SOURCES [==[${_srcs}]==])\n")
    # What set_source_files_properties() gave a file, in this directory.
    foreach(_s IN LISTS _srcs)
        foreach(_p COMPILE_DEFINITIONS COMPILE_OPTIONS INCLUDE_DIRECTORIES OBJECT_DEPENDS LANGUAGE)
            get_source_file_property(_x "${_s}" ${_p})
            if(_x)
                string(APPEND _r "set_source_files_properties([==[${_s}]==] PROPERTIES ${_p} [==[${_x}]==])\n")
            endif()
        endforeach()
    endforeach()

    # Anything of this build dir, or of a target the builder does not have: not shared.
    string(FIND "${_r}" "$<TARGET" _gx)
    file(TO_CMAKE_PATH "${CMAKE_BINARY_DIR}" _bin)
    string(FIND "${_r}" "${_bin}/" _bx)
    if(NOT _gx EQUAL -1 OR NOT _bx EQUAL -1)
        message(STATUS "DIL: dil_support not shared (it depends on ${CMAKE_BINARY_DIR})")
        return()
    endif()

    string(SHA1 _key "${_r}")
    string(SUBSTRING "${_key}" 0 12 _key)
    set(_dir "${DIL_SHARED_SUPPORT_DIR}/${_key}")
    # Written only when it changes: the builder configures again when it does.
    set(_recipe "${_dir}/recipe.cmake")
    set(_old "")
    if(EXISTS "${_recipe}")
        file(READ "${_recipe}" _old)
    endif()
    if(NOT _old STREQUAL _r)
        # Written whole and renamed into place: a configure of another project with the same key, at
        # the same moment, reads the old recipe or the new one, never half of one.
        string(RANDOM LENGTH 8 _tmp)
        file(WRITE "${_recipe}.${_tmp}.tmp" "${_r}")
        file(RENAME "${_recipe}.${_tmp}.tmp" "${_recipe}")
    endif()
    # cmake-suite.ps1 reads which key this project wants.
    file(WRITE "${CMAKE_BINARY_DIR}/dil_shared_support.txt" "${_key}\n")

    if(DIL_SHARED_SUPPORT_BUILD)
        _dil_share_support_build("${_dir}" "${_key}")
        # The library gone (the version reinstalled, its support/ cleared): CMake runs again and
        # builds it, rather than the link failing on a path that is not there.
        if(CMAKE_CONFIGURATION_TYPES)
            foreach(_c IN LISTS CMAKE_CONFIGURATION_TYPES)
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_dir}/lib/${_c}/built.ok")
            endforeach()
        else()
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_dir}/lib/${CMAKE_BUILD_TYPE}/built.ok")
        endif()
        if(_moved)
            set(_names "")
            foreach(_s IN LISTS _moved)
                get_filename_component(_n "${_s}" NAME)
                list(APPEND _names "${_n}")
            endforeach()
            string(REPLACE ";" ", " _names "${_names}")
            message(STATUS "DIL: compiled in this build's dil_support beside the shared one: ${_names}")
        endif()
    endif()

    # What is left of dil_support: the stub, and in build mode the sources tied to this build dir, still
    # compiled by dil_support itself -- its own flags in their own order, its generated-header deps kept --
    # so every target that links dil_support gets them, not only the one that made it. The two libraries
    # then refer to each other, which the linkers DIL builds with (lld, lld-link, ld64) resolve in any order.
    set_property(TARGET dil_support PROPERTY SOURCES "${DIL_ROOT}/cmake/dil_shared_support_stub.cpp" ${_moved})
    set_property(TARGET dil_support PROPERTY DIL_SHARED_KEY "${_key}")   # what _dil_share_controls_now asks
    # First on the link line, ahead of what it needs (dil_opus, ...): an order a
    # single-pass linker relies on.
    set(_shared "${_dir}/lib/$<CONFIG>/${CMAKE_STATIC_LIBRARY_PREFIX}dil_support${CMAKE_STATIC_LIBRARY_SUFFIX}")
    foreach(_p LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
        get_target_property(_l dil_support ${_p})
        if(NOT _l)
            set(_l "")
        endif()
        set_property(TARGET dil_support PROPERTY ${_p} "${_shared}" ${_l})
    endforeach()
    message(STATUS "DIL: dil_support shared as ${_key} (${_dir})")
endfunction()

# ---------------------------------------------------------------------------
# The controls, shared the same way (2026-10-30)
# ---------------------------------------------------------------------------
#
# dil_add_ui() runs dilc on every shipped control into the project's own gen
# dir and compiles the lot into the target: some seventy files a project, the
# same files in every test project of a style -- but not the same text, as each
# names its own build dir in its #line directives. Shared, they are generated
# and compiled once under <DIL_SHARED_SUPPORT_DIR>/<key>/ (gen/ and
# lib/<config>/dil_controls.lib), <key> a hash of the controls, dilc and its
# arguments and the flags the target compiles them with; the target keeps its
# own screens' code, finds the controls' headers in that gen/ and links the
# library. Nothing in a control's code registers itself at start-up, so a
# static library loses nothing.
#
# The flags are the target's last ones -- set after dil_add_ui() too -- so the
# decision waits for the end of the directory (cmake_language(DEFER)). The
# controls stay the project's own when dil_support is not shared, or when
# anything they would be compiled with names this build dir.

# Every dil_add_ui() target registers, saying whether it could share ($ok: no
# control shadowed, no .req/.qry/.nav). The project's targets write their
# controls into one gen dir, so they share all or none: one that keeps its own
# keeps the files there that a shared one would have to remove or be shadowed
# by. One deferred call per project decides, once every target is made.
function(_dil_share_controls target ok gen ns files args)
    set_property(GLOBAL PROPERTY _DIL_SC_OK_${target} "${ok}")
    set_property(GLOBAL PROPERTY _DIL_SC_GEN_${target} "${gen}")
    set_property(GLOBAL PROPERTY _DIL_SC_NS_${target} "${ns}")
    set_property(GLOBAL PROPERTY _DIL_SC_FILES_${target} "${files}")
    set_property(GLOBAL PROPERTY _DIL_SC_ARGS_${target} "${args}")
    get_property(_targets GLOBAL PROPERTY _DIL_SC_TARGETS)
    if(NOT _targets)
        cmake_language(EVAL CODE "cmake_language(DEFER DIRECTORY [[${CMAKE_SOURCE_DIR}]] CALL _dil_share_controls_all)")
    endif()
    set_property(GLOBAL APPEND PROPERTY _DIL_SC_TARGETS ${target})
endfunction()

function(_dil_share_controls_all)
    get_property(_targets GLOBAL PROPERTY _DIL_SC_TARGETS)
    foreach(_t IN LISTS _targets)
        get_property(_ok GLOBAL PROPERTY _DIL_SC_OK_${_t})
        if(_ok)
            _dil_share_controls_now(${_t} CHECK _ok)
        endif()
        if(NOT _ok)
            message(STATUS "DIL: controls not shared: ${_t} keeps its own, and ${_targets} write into one gen dir")
            return()
        endif()
    endforeach()
    foreach(_t IN LISTS _targets)
        _dil_share_controls_now(${_t} APPLY _ok)
    endforeach()
endfunction()

# CHECK sets $out to whether the target can share; APPLY shares it.
function(_dil_share_controls_now target mode out)
    set(${out} FALSE PARENT_SCOPE)
    get_property(_gen   GLOBAL PROPERTY _DIL_SC_GEN_${target})
    get_property(_ns    GLOBAL PROPERTY _DIL_SC_NS_${target})
    get_property(_files GLOBAL PROPERTY _DIL_SC_FILES_${target})
    get_property(_args  GLOBAL PROPERTY _DIL_SC_ARGS_${target})
    get_target_property(_support_key dil_support DIL_SHARED_KEY)
    if(NOT _support_key)
        return()   # dil_support is the project's own: so are its controls
    endif()

    set(_r "# The controls as the projects with this key compile them (dil/cmake/dil_shared_support.cmake).\n")
    string(APPEND _r "set(DIL_SS_KIND controls)\n")
    string(APPEND _r "set(DIL_SS_LIB [==[${CMAKE_STATIC_LIBRARY_PREFIX}dil_controls${CMAKE_STATIC_LIBRARY_SUFFIX}]==])\n")
    foreach(_v IN LISTS _DIL_SS_VARS)
        if(NOT _v MATCHES "^CMAKE_C_")
            string(APPEND _r "set(DIL_SS_VAR_${_v} [==[${${_v}}]==])\n")
        endif()
    endforeach()
    # The target's own flags; of its include dirs, not its gen dir, which the shared gen/ stands for.
    foreach(_p IN LISTS _DIL_SS_PROPS)
        get_target_property(_x ${target} ${_p})
        if(NOT _x)
            set(_x "")
        endif()
        if(_p STREQUAL "INCLUDE_DIRECTORIES")
            list(REMOVE_ITEM _x "${_gen}")
        endif()
        string(APPEND _r "set(DIL_SS_${_p} [==[${_x}]==])\n")
    endforeach()
    # ...and what its sources get from what it links (dil_support's include
    # root, dil_test's), followed through what those link in turn.
    set(_defs "")
    set(_opts "")
    set(_incs "")
    set(_feat "")
    get_target_property(_todo ${target} LINK_LIBRARIES)
    if(NOT _todo)
        set(_todo "")
    endif()
    set(_done "")
    while(_todo)
        list(POP_FRONT _todo _t)
        if(_t IN_LIST _done OR NOT TARGET ${_t})
            continue()
        endif()
        list(APPEND _done ${_t})
        get_target_property(_x ${_t} INTERFACE_COMPILE_DEFINITIONS)
        if(_x)
            list(APPEND _defs ${_x})
        endif()
        get_target_property(_x ${_t} INTERFACE_COMPILE_OPTIONS)
        if(_x)
            list(APPEND _opts ${_x})
        endif()
        get_target_property(_x ${_t} INTERFACE_INCLUDE_DIRECTORIES)
        if(_x)
            list(APPEND _incs ${_x})
        endif()
        get_target_property(_x ${_t} INTERFACE_COMPILE_FEATURES)
        if(_x)
            list(APPEND _feat ${_x})
        endif()
        get_target_property(_x ${_t} INTERFACE_LINK_LIBRARIES)
        if(_x)
            list(APPEND _todo ${_x})
        endif()
    endwhile()
    string(APPEND _r "set(DIL_SS_IFACE_DEFINITIONS [==[${_defs}]==])\n")
    string(APPEND _r "set(DIL_SS_IFACE_OPTIONS [==[${_opts}]==])\n")
    string(APPEND _r "set(DIL_SS_IFACE_INCLUDES [==[${_incs}]==])\n")
    string(APPEND _r "set(DIL_SS_IFACE_FEATURES [==[${_feat}]==])\n")
    string(APPEND _r "set(DIL_SS_DILC [==[${DILC_EXE}]==])\n")
    string(APPEND _r "set(DIL_SS_NAMESPACE [==[${_ns}]==])\n")
    string(APPEND _r "set(DIL_SS_DILC_ARGS [==[${_args}]==])\n")
    string(APPEND _r "set(DIL_SS_CONTROLS [==[${_files}]==])\n")
    # Compiled against dil_support's headers with its flags: of that key.
    string(APPEND _r "# with dil_support ${_support_key}\n")

    string(FIND "${_r}" "$<TARGET" _gx)
    file(TO_CMAKE_PATH "${CMAKE_BINARY_DIR}" _bin)
    string(FIND "${_r}" "${_bin}/" _bx)
    if(NOT _gx EQUAL -1 OR NOT _bx EQUAL -1)
        message(STATUS "DIL: ${target}'s controls not shared (they depend on ${CMAKE_BINARY_DIR})")
        return()
    endif()
    if(mode STREQUAL "CHECK")
        set(${out} TRUE PARENT_SCOPE)
        return()
    endif()

    string(SHA1 _key "${_r}")
    string(SUBSTRING "${_key}" 0 12 _key)
    set(_key "ctl-${_key}")
    set(_dir "${DIL_SHARED_SUPPORT_DIR}/${_key}")
    set(_recipe "${_dir}/recipe.cmake")
    set(_old "")
    if(EXISTS "${_recipe}")
        file(READ "${_recipe}" _old)
    endif()
    if(NOT _old STREQUAL _r)
        file(WRITE "${_recipe}" "${_r}")
    endif()
    # After dil_support's key: cmake-suite.ps1 builds them in this order.
    file(STRINGS "${CMAKE_BINARY_DIR}/dil_shared_support.txt" _have)
    if(NOT _key IN_LIST _have)
        file(APPEND "${CMAKE_BINARY_DIR}/dil_shared_support.txt" "${_key}\n")
    endif()

    # The controls' generated files leave the target, and leave what the
    # target's own generated files wait on.
    set(_ctl_out "")
    foreach(_c IN LISTS _files)
        get_filename_component(_name "${_c}" NAME)
        string(REGEX REPLACE "\\.dil$" "" _stem "${_name}")
        list(APPEND _ctl_out "${_gen}/${_stem}.dil.cpp" "${_gen}/${_stem}.dil.h")
    endforeach()
    get_target_property(_srcs ${target} SOURCES)
    set(_kept "")
    foreach(_s IN LISTS _srcs)
        if(NOT _s IN_LIST _ctl_out)
            list(APPEND _kept "${_s}")
        endif()
    endforeach()
    set_property(TARGET ${target} PROPERTY SOURCES ${_kept})
    # A copy an older, unshared build generated here goes: an #include "x.dil.h"
    # looks in its own file's dir first, and would take it over the shared one.
    # (No target of the project generates them now: all or none share.)
    file(REMOVE ${_ctl_out})
    foreach(_s IN LISTS _kept)
        if(_s MATCHES "\\.cpp$")
            get_source_file_property(_od "${_s}" OBJECT_DEPENDS)
            if(_od)
                list(REMOVE_ITEM _od ${_ctl_out})
                set_source_files_properties("${_s}" PROPERTIES OBJECT_DEPENDS "${_od}")
            endif()
        endif()
    endforeach()
    # Before its own gen dir: a control's header an older, unshared build left there must not win.
    target_include_directories(${target} BEFORE PRIVATE "${_dir}/gen")
    target_link_libraries(${target} PRIVATE
        "${_dir}/lib/$<CONFIG>/${CMAKE_STATIC_LIBRARY_PREFIX}dil_controls${CMAKE_STATIC_LIBRARY_SUFFIX}")
    message(STATUS "DIL: ${target}'s controls shared as ${_key} (${_dir})")
    set(${out} TRUE PARENT_SCOPE)
endfunction()
