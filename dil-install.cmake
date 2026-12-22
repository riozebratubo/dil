# dil-install.cmake -- installed DIL versions: one folder per version, built once, shared by every app.
#
#     cmake -DVERSION=1.0.0 -P dil-install.cmake        # install 1.0.0 (nothing to do when it is there)
#     cmake -DVERSION=1.0.0 -DFORCE=ON -P dil-install.cmake   # throw it away and install it again
#     cmake -DLIST=ON -P dil-install.cmake              # what is installed
#     cmake -DVERSION=1.2 -P dil-install.cmake          # a selector: the version it picks (DIL_VERSIONS.md)
#
# dil-install.ps1 / dil-install.sh are the same thing with a CMake found for you. dil-use.cmake includes
# this file and calls dil_install_ensure() when an app's Manifest.json names a version that is not
# installed, so a build never needs it run by hand.
#
# A version is the git tag of that name in this repository -- the bare version, "1.0.0", never "v1.0.0" --
# and its dil/ directory with the build scripts: the apps, samples and tests at the tag are not part of
# it. Installing it:
#
#   <DIL_HOME>/<version>/dil/           dil/ as `git archive <tag>` has it (never the working tree)
#   <DIL_HOME>/<version>/build.ps1 ...  LICENSE and the tag's build scripts (build.*, deploy.*, dil-use.cmake,
#                                       dil-install.*, keys/, tools/{windows,linux,macos,ios,android},
#                                       tools/variants.*), so the install builds apps on its own with
#                                       -LocalDil: Build All runs them
#   <DIL_HOME>/<version>/build/host/    dil/ configured on its own; it builds dilc, as for any app:
#   <DIL_HOME>/<version>/build/dilc/    dilc's build tree, and bin/dilc(.exe)
#   <DIL_HOME>/<version>/support/<key>/ dil_support built once per set of app flags, as apps ask
#                                       (dil/cmake/dil_shared_support.cmake)
#   <DIL_HOME>/<version>/installed.txt  written last: a folder without it is a half-made install, and
#                                       is made again from scratch
#
# DIL_HOME is the environment variable, else C:/DIL on Windows and ~/.dil elsewhere. The tag's
# dil/dil_version.h must say the same version, or the install stops: a tag on the wrong commit is
# caught here rather than at an app's run time.

# Only when run as a script: included (dil-use.cmake), it must not reset the app's policies.
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    cmake_minimum_required(VERSION 3.20)
endif()

# The repository the tags are taken from: this one, unless DIL_INSTALL_REPO (a variable, or the
# environment's) names another -- a mirror, or tests\dil-versions' throwaway repository.
if(NOT DIL_INSTALL_REPO)
    if(DEFINED ENV{DIL_INSTALL_REPO} AND NOT "$ENV{DIL_INSTALL_REPO}" STREQUAL "")
        file(TO_CMAKE_PATH "$ENV{DIL_INSTALL_REPO}" DIL_INSTALL_REPO)
    else()
        set(DIL_INSTALL_REPO "${CMAKE_CURRENT_LIST_DIR}")
    endif()
endif()

# The folder versions go in. With ALLOW_RELATIVE, a relative DIL_HOME gives "" instead of an error: for a
# caller that only asks whether a path is in an install tree (dil-use.cmake on the working tree).
function(dil_install_home out)
    cmake_parse_arguments(_a "ALLOW_RELATIVE" "" "" ${ARGN})
    if(DIL_HOME)
        set(_h "${DIL_HOME}")
    elseif(DEFINED ENV{DIL_HOME} AND NOT "$ENV{DIL_HOME}" STREQUAL "")
        set(_h "$ENV{DIL_HOME}")
    elseif(CMAKE_HOST_WIN32)
        set(_h "C:/DIL")
    else()
        set(_h "$ENV{HOME}/.dil")
    endif()
    file(TO_CMAKE_PATH "${_h}" _h)
    # Absolute only: a relative one would mean another folder to every caller -- the shell's for
    # dil-install, each app's source dir for its configure (one install per app), the repository for git.
    if(NOT IS_ABSOLUTE "${_h}" AND _a_ALLOW_RELATIVE)
        set(${out} "" PARENT_SCOPE)
        return()
    elseif(NOT IS_ABSOLUTE "${_h}")
        message(FATAL_ERROR "DIL_HOME \"${_h}\" is relative: give the folder DIL versions go in as a full path")
    endif()
    set(${out} "${_h}" PARENT_SCOPE)
endfunction()

# <out> is ON when <v> is a version: major.minor.patch or major.minor.patch.build, each part a whole
# number without a leading zero ("1.0.0", "1.0.0.1", "1.10.0"; not "01.0.0" or "1.00.0", which
# VERSION_EQUAL would take for "1.0.0" though they are other tags and other install folders).
function(_dil_install_is_version out v)
    set(_n "(0|[1-9][0-9]*)")
    if(v MATCHES "^${_n}\\.${_n}\\.${_n}(\\.${_n})?$")
        set(${out} ON PARENT_SCOPE)
    else()
        set(${out} OFF PARENT_SCOPE)
    endif()
endfunction()

# Fails unless <version> is major.minor.patch, or major.minor.patch.build: "1.0.0" and "1.0.0.1" are
# both versions (and two different ones: "1.0.0.0" is its own tag, not another name for "1.0.0").
function(dil_install_check_version version)
    _dil_install_is_version(_ok "${version}")
    if(NOT _ok)
        message(FATAL_ERROR "DIL version \"${version}\": a version is major.minor.patch[.build], like 1.0.0 or 1.0.0.1, "
                            "with no leading zeros (the git tag of the same name, without a \"v\")")
    endif()
endfunction()

# <out> is ON when <a> and <b> are both versions and the same one, a three-part version counting as
# build 0: "1.0.0" and "1.0.0.0" are the same, "1.0.0" and "1.0.0.1" are not (CMake's VERSION_EQUAL pads
# missing parts with 0). Anything that is not a version is the same as nothing.
function(dil_install_same_version out a b)
    _dil_install_is_version(_a "${a}")
    _dil_install_is_version(_b "${b}")
    set(${out} OFF PARENT_SCOPE)
    if(_a AND _b)
        dil_version_compare(_c "${a}" "${b}")
        if(_c EQUAL 0)
            set(${out} ON PARENT_SCOPE)
        endif()
    endif()
endfunction()

# ---- Comparing, selecting and resolving versions (DIL_VERSIONS.md has the rules) -------------------------

# <out> gets <a> compared with <b>, both versions: -1 (older), 0 (the same) or 1 (newer). Part by part,
# a missing build part counting as 0. A part is compared by its length first, then its digits, so a part
# of any size compares right (no leading zeros: the longer number is the larger), where CMake's
# VERSION_LESS reads each one into a machine integer.
function(dil_version_compare out a b)
    string(REPLACE "." ";" _a "${a}.0")
    string(REPLACE "." ";" _b "${b}.0")
    foreach(_i RANGE 3)
        list(GET _a ${_i} _x)
        list(GET _b ${_i} _y)
        if("${_x}" STREQUAL "${_y}")
            continue()
        endif()
        string(LENGTH "${_x}" _lx)
        string(LENGTH "${_y}" _ly)
        if(_lx LESS _ly OR (_lx EQUAL _ly AND "${_x}" STRLESS "${_y}"))
            set(${out} -1 PARENT_SCOPE)
        else()
            set(${out} 1 PARENT_SCOPE)
        endif()
        return()
    endforeach()
    set(${out} 0 PARENT_SCOPE)
endfunction()

# dil_version_max(<out> <version>...): the newest of the versions after <out> (all versions, as
# _dil_install_is_version takes them), "" when there are none. One pass, one comparison per version
# with the newest so far: O(n), no sort. Of two that are the same version ("1.0.0" and "1.0.0.0") the
# four-part one wins, whatever their order.
function(dil_version_max out)
    set(_best "")
    foreach(_v IN LISTS ARGN)
        if(_best STREQUAL "")
            set(_best "${_v}")
            continue()
        endif()
        dil_version_compare(_c "${_v}" "${_best}")
        if(_c EQUAL 1 OR (_c EQUAL 0 AND _v MATCHES "^[^.]+\\.[^.]+\\.[^.]+\\.[^.]+$"))
            set(_best "${_v}")
        endif()
    endforeach()
    set(${out} "${_best}" PARENT_SCOPE)
endfunction()

# <out> gets the parts a selector fixes, joined by "." ("1", "1.2", "1.2.3", "1.2.3.4"), or the
# configure fails. A selector is:
#   1  1.  1.*              the newest 1.x.x.x
#   1.2  1.2.  1.2.*        the newest 1.2.x.x
#   1.2.3  1.2.3.  1.2.3.*  the newest 1.2.3.x -- 1.2.3 itself counts as 1.2.3.0
#   1.2.3.4                 1.2.3.4 only (1.2.3 when it is 1.2.3.0)
# Each part a whole number with no leading zeros, as in a version.
function(dil_version_selector out sel)
    set(_n "(0|[1-9][0-9]*)")
    if(sel MATCHES "^${_n}\\.${_n}\\.${_n}\\.${_n}$")
        set(${out} "${sel}" PARENT_SCOPE)
    elseif(sel MATCHES "^(${_n}(\\.${_n})?(\\.${_n})?)(\\.|\\.\\*)?$")
        set(${out} "${CMAKE_MATCH_1}" PARENT_SCOPE)
    else()
        message(FATAL_ERROR "DIL version \"${sel}\": a version is major.minor.patch[.build], like 1.0.0 or 1.0.0.1, "
                            "with no leading zeros (the git tag of the same name, without a \"v\"), or a selector "
                            "for the newest one under a prefix: \"1\", \"1.\" or \"1.*\"; \"1.2\", \"1.2.\" or "
                            "\"1.2.*\"; \"1.2.3\", \"1.2.3.\" or \"1.2.3.*\" (DIL_VERSIONS.md)")
    endif()
endfunction()

# dil_version_resolve(<out> <selector>)
#
# <out> gets the version <selector> picks: the newest of the versions it matches among this repository's
# tags (DIL_INSTALL_REPO) and the versions installed in DIL_HOME, together -- so an install whose tag this
# clone has not fetched still counts, and a tag not installed yet is installed by dil_install_ensure.
# Names that are not versions (other tags, half-made installs) are passed over. Fails when nothing
# matches. The result is a tag or folder name exactly as spelled there ("1.0.0", not "1.0.0.0").
function(dil_version_resolve out selector)
    dil_version_selector(_prefix "${selector}")
    set(_names "")
    find_package(Git QUIET)
    if(GIT_EXECUTABLE)
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" tag -l
                        RESULT_VARIABLE _rc OUTPUT_VARIABLE _tags ERROR_QUIET)
        if(_rc EQUAL 0)
            string(REGEX REPLACE "[\r\n]+" ";" _tags "${_tags}")
            list(APPEND _names ${_tags})
        endif()
    endif()
    dil_install_home(_home)
    if(IS_DIRECTORY "${_home}")
        file(GLOB _dirs LIST_DIRECTORIES true RELATIVE "${_home}" "${_home}/*")
        foreach(_d IN LISTS _dirs)
            if(EXISTS "${_home}/${_d}/installed.txt")
                list(APPEND _names "${_d}")
            endif()
        endforeach()
    endif()
    # The matching ones: a version whose first parts (build 0 when it has three) are the prefix's.
    set(_n "(0|[1-9][0-9]*)")
    set(_matching "")
    foreach(_v IN LISTS _names)
        if(_v MATCHES "^${_n}\\.${_n}\\.${_n}$")
            set(_full "${_v}.0.")
        elseif(_v MATCHES "^${_n}\\.${_n}\\.${_n}\\.${_n}$")
            set(_full "${_v}.")
        else()
            continue()
        endif()
        string(FIND "${_full}" "${_prefix}." _at)
        if(_at EQUAL 0)
            list(APPEND _matching "${_v}")
        endif()
    endforeach()
    dil_version_max(_best ${_matching})
    if(_best STREQUAL "")
        if(_prefix MATCHES "^[^.]+\\.[^.]+\\.[^.]+\\.[^.]+$")
            set(_what "${_prefix}")
        else()
            set(_what "${_prefix}.x")
        endif()
        message(FATAL_ERROR "DIL \"${selector}\": no version matches it -- no tag in ${DIL_INSTALL_REPO} and "
                            "nothing installed in ${_home} is ${_what}. A DIL version is installed from the tag "
                            "of the same name (`git tag <version> <commit>`, no \"v\"); `git fetch --tags` "
                            "brings ones made elsewhere.")
    endif()
    set(${out} "${_best}" PARENT_SCOPE)
endfunction()

# dilc's path inside an installed version.
function(dil_install_dilc out root)
    if(CMAKE_HOST_WIN32)
        set(${out} "${root}/build/dilc/bin/dilc.exe" PARENT_SCOPE)
    else()
        set(${out} "${root}/build/dilc/bin/dilc" PARENT_SCOPE)
    endif()
endfunction()

function(_dil_install_run what)
    execute_process(COMMAND ${ARGN} RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "DIL install: ${what} failed (${_rc}):\n${_out}")
    endif()
    set(_dil_install_out "${_out}" PARENT_SCOPE)
endfunction()

# An installed version whose tag has moved since (made again, or another one fetched): said, not
# acted on -- the install is what apps were built with, and only -Force replaces it.
function(_dil_install_check_tag version mark)
    find_package(Git QUIET)
    if(NOT GIT_EXECUTABLE)
        return()
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" rev-parse -q --verify
                            "refs/tags/${version}^{commit}"
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _now ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    file(STRINGS "${mark}" _had REGEX "^commit ")
    string(REPLACE "commit " "" _had "${_had}")
    if(_rc EQUAL 0 AND _had AND NOT _now STREQUAL _had)
        message(WARNING "DIL ${version} is installed from ${_had}, but the tag ${version} is now ${_now}. "
                        "The install is kept; `dil-install.ps1 ${version} -Force` (or --force) makes it again.")
    endif()
endfunction()

# dil_install_ensure(<version> <out_root> [FORCE])
#
# <out_root> gets <DIL_HOME>/<version>, installed: as it was, or made now. One install at a time per
# version (a lock beside the folder); one that waited finds it done.
function(dil_install_ensure version out_root)
    cmake_parse_arguments(_a "FORCE" "" "" ${ARGN})
    dil_install_check_version("${version}")
    dil_install_home(_home)
    set(_root "${_home}/${version}")
    set(_mark "${_root}/installed.txt")
    set(${out_root} "${_root}" PARENT_SCOPE)
    # Installed means installed.txt and the dilc it vouches for: a build/ deleted by hand is a half-made
    # install too, made again below.
    dil_install_dilc(_dilc "${_root}")
    if(EXISTS "${_mark}" AND NOT EXISTS "${_dilc}")
        message(STATUS "DIL install: ${version} has lost its dilc (${_dilc}); installing it again")
        file(REMOVE "${_mark}")
    endif()
    if(EXISTS "${_mark}" AND NOT _a_FORCE)
        _dil_install_check_tag("${version}" "${_mark}")
        return()
    endif()

    file(MAKE_DIRECTORY "${_home}")
    file(LOCK "${_home}/${version}.lock" GUARD FUNCTION TIMEOUT 7200 RESULT_VARIABLE _lr)
    if(_lr)
        message(FATAL_ERROR "DIL install: could not lock ${_home}/${version}.lock (${_lr})")
    endif()
    if(EXISTS "${_mark}" AND NOT _a_FORCE)
        return()   # another configure installed it while this one waited
    endif()

    # The tag, in the repository this file is in.
    find_package(Git QUIET)
    if(NOT GIT_EXECUTABLE)
        message(FATAL_ERROR "DIL install: git was not found; installing DIL ${version} takes its tag from "
                            "${DIL_INSTALL_REPO}")
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" rev-parse -q --verify
                            "refs/tags/${version}^{commit}"
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _commit ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _rc EQUAL 0 OR _commit STREQUAL "")
        message(FATAL_ERROR "DIL install: there is no tag \"${version}\" in ${DIL_INSTALL_REPO}. A DIL version "
                            "is installed from the tag of the same name (`git tag ${version} <commit>`, no "
                            "\"v\"); `git fetch --tags` brings ones made elsewhere.")
    endif()

    message(STATUS "DIL install: ${version} (${_commit}) into ${_root}")
    if(EXISTS "${_root}")
        file(REMOVE_RECURSE "${_root}")   # half made, or FORCE
    endif()
    file(MAKE_DIRECTORY "${_root}")

    # dil/ at the tag. A tar file beside the folder rather than a pipe: execute_process cannot pipe binary
    # output into another process portably.
    set(_tar "${_home}/${version}.tar")
    _dil_install_run("git archive ${version}"
        "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" archive --format=tar -o "${_tar}" "${_commit}" dil)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xf "${_tar}" WORKING_DIRECTORY "${_root}"
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
    file(REMOVE "${_tar}")
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "DIL install: unpacking dil/ failed:\n${_out}")
    endif()

    # A dil/ from before installed versions existed (2026-11-10) cannot be one: its manifest reader refuses
    # the "dil" key that picks it, and it has no shared dil_support builder.
    if(NOT EXISTS "${_root}/dil/cmake/shared_support/CMakeLists.txt")
        file(REMOVE_RECURSE "${_root}")
        message(FATAL_ERROR "DIL install: tag ${version} (${_commit}) predates installable DIL versions (its dil/ has "
                            "no cmake/shared_support): versions start at the first tag made on a commit that has "
                            "dil-install.cmake.")
    endif()

    # The build scripts at the tag, and what they call, so an install builds apps by itself: its
    # build.ps1 / build.sh (with -LocalDil / --local-dil) build against its own dil/ and set DIL_ROOT to
    # it, which an app's CMakeLists.txt takes dil-use.cmake from (Build All runs them). Only what the
    # tag has: an older one lacks some, and an install made before this has none (Build All says so).
    set(_scripts LICENSE build.ps1 build.sh build.bat deploy.bat deploy.sh dil-use.cmake dil-install.cmake
                 dil-install.ps1 dil-install.sh find-dil.cmake keys tools/windows tools/linux tools/macos tools/ios
                 tools/android tools/variants.ps1 tools/variants.py tools/dil-root.ps1 tools/dil-root.sh)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" ls-tree --name-only "${_commit}" -- ${_scripts}
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _have ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REPLACE "\n" ";" _have "${_have}")
    if(_rc EQUAL 0 AND _have)
        _dil_install_run("git archive ${version} (the build scripts)"
            "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" archive --format=tar -o "${_tar}" "${_commit}" ${_have})
        execute_process(COMMAND "${CMAKE_COMMAND}" -E tar xf "${_tar}" WORKING_DIRECTORY "${_root}"
                        RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
        file(REMOVE "${_tar}")
        if(NOT _rc EQUAL 0)
            message(FATAL_ERROR "DIL install: unpacking the build scripts failed:\n${_out}")
        endif()
    endif()

    # The tag's own idea of its version.
    set(_vh "${_root}/dil/dil_version.h")
    if(NOT EXISTS "${_vh}")
        message(FATAL_ERROR "DIL install: tag ${version} has no dil/dil_version.h")
    endif()
    file(STRINGS "${_vh}" _line REGEX "#define DIL_VERSION_STRING ")
    set(_says "")
    if(_line MATCHES "\"([^\"]*)\"")
        set(_says "${CMAKE_MATCH_1}")
    endif()
    dil_install_same_version(_same "${_says}" "${version}")
    if(NOT _same)
        file(REMOVE_RECURSE "${_root}")
        message(FATAL_ERROR "DIL install: tag ${version} (${_commit}) is DIL \"${_says}\" by its "
                            "dil/dil_version.h. Tag the commit whose dil_version.h says ${version}.")
    endif()

    # dilc, by dil/ configured on its own (dil/CMakeLists.txt's standalone mode): the same host build an
    # app's configure would run, into <root>/build/dilc.
    message(STATUS "DIL install: building dilc ${version} (a few minutes, this once)")
    # Inside an app's configure, that configure's generator: the Android SDK's CMake has no default one
    # for a Visual Studio newer than itself. (dil/ alone enables no language, so needs no compiler.)
    set(_gen "")
    if(CMAKE_GENERATOR)
        set(_gen -G "${CMAKE_GENERATOR}")
        if(CMAKE_MAKE_PROGRAM)
            list(APPEND _gen "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
        endif()
    endif()
    _dil_install_run("configuring dil/" "${CMAKE_COMMAND}" -S "${_root}/dil" -B "${_root}/build/host" ${_gen})
    _dil_install_run("building dilc" "${CMAKE_COMMAND}" --build "${_root}/build/host")
    dil_install_dilc(_dilc "${_root}")
    if(NOT EXISTS "${_dilc}")
        message(FATAL_ERROR "DIL install: the build left no dilc at ${_dilc}:\n${_dil_install_out}")
    endif()
    execute_process(COMMAND "${_dilc}" --version OUTPUT_VARIABLE _said OUTPUT_STRIP_TRAILING_WHITESPACE)
    set(_same OFF)
    if(_said MATCHES "^dilc (.+)$")
        dil_install_same_version(_same "${CMAKE_MATCH_1}" "${version}")
    endif()
    if(NOT _same)
        message(FATAL_ERROR "DIL install: ${_dilc} says \"${_said}\", not \"dilc ${version}\"")
    endif()

    string(TIMESTAMP _now "%Y-%m-%dT%H:%M:%S")
    file(WRITE "${_mark}" "version ${version}\ncommit ${_commit}\ninstalled ${_now}\nfrom ${DIL_INSTALL_REPO}\n")
    message(STATUS "DIL install: ${version} done (${_root})")
endfunction()

# The installed versions, one "<version> <commit>" line each, in <out>.
function(dil_install_list out)
    dil_install_home(_home)
    set(_lines "")
    if(IS_DIRECTORY "${_home}")
        file(GLOB _dirs LIST_DIRECTORIES true RELATIVE "${_home}" "${_home}/*")
        list(SORT _dirs COMPARE NATURAL)
        foreach(_d IN LISTS _dirs)
            if(EXISTS "${_home}/${_d}/installed.txt")
                file(STRINGS "${_home}/${_d}/installed.txt" _c REGEX "^commit ")
                string(REPLACE "commit " "" _c "${_c}")
                list(APPEND _lines "${_d} ${_c}")
            elseif(IS_DIRECTORY "${_home}/${_d}")
                list(APPEND _lines "${_d} (incomplete: installed again when next asked for)")
            endif()
        endforeach()
    endif()
    set(${out} "${_lines}" PARENT_SCOPE)
endfunction()

# Run as a script.
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
    dil_install_home(_dil_home)
    if(LIST)
        dil_install_list(_dil_lines)
        if(NOT _dil_lines)
            message("no DIL versions installed in ${_dil_home}")
        else()
            message("DIL versions in ${_dil_home}:")
            foreach(_l IN LISTS _dil_lines)
                message("  ${_l}")
            endforeach()
        endif()
    elseif(NOT VERSION)
        message(FATAL_ERROR "usage: cmake -DVERSION=<major.minor.patch[.build] or a selector like 1.2.*> [-DFORCE=ON] [-DDIL_HOME=<dir>] "
                            "-P dil-install.cmake\n       cmake -DLIST=ON -P dil-install.cmake")
    else()
        # A selector ("1.2") installs the version it picks, as an app's configure would.
        dil_version_resolve(_dil_version "${VERSION}")
        if(NOT _dil_version STREQUAL VERSION)
            message(STATUS "DIL \"${VERSION}\" is ${_dil_version}")
        endif()
        if(FORCE)
            dil_install_ensure("${_dil_version}" _dil_root FORCE)
        else()
            dil_install_ensure("${_dil_version}" _dil_root)
        endif()
        message("DIL ${_dil_version}: ${_dil_root}")
    endif()
endif()
