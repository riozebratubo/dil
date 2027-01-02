# dil-install.cmake -- installed DIL versions: one folder per version, built once, shared by every app.
#
#     cmake -DVERSION=1.0.0 -P dil-install.cmake        # install 1.0.0 (nothing to do when it is there)
#     cmake -DVERSION=1.0.0 -DFORCE=ON -P dil-install.cmake   # throw it away and install it again
#     cmake -DLIST=ON -P dil-install.cmake              # what is installed
#     cmake -DVERSION=1.2 -P dil-install.cmake          # a selector: the version it picks (DIL_VERSIONS.md)
#     cmake -DVERSION=1.0.0.8 -DLOCAL=ON -P dil-install.cmake  # this checkout's files as they are now, as 1.0.0.8
#     cmake -DVERSION=1.0.0 -DGITHUB=ON -P dil-install.cmake   # the tag on GitHub, whatever this clone has fetched
#
# LOCAL needs no tag and no commit: it takes the working tree (new files too, ignored ones not), and the
# installed copy's dil_version.h is made to say the version asked for; the checkout is left as it is.
# GITHUB reads the tags of DIL_GITHUB_REPO (a variable, or the environment's; default DIL's repository).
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

# Where -DGITHUB=ON looks for versions.
if(NOT DIL_GITHUB_REPO)
    if(DEFINED ENV{DIL_GITHUB_REPO} AND NOT "$ENV{DIL_GITHUB_REPO}" STREQUAL "")
        set(DIL_GITHUB_REPO "$ENV{DIL_GITHUB_REPO}")
    else()
        set(DIL_GITHUB_REPO "https://github.com/riozebratubo/dil.git")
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

# dil_version_match(<out> <prefix> <name>...): the newest version among the names whose first parts (build 0
# when it has three) are <prefix>'s (dil_version_selector), "" when there is none. Names that are not
# versions are passed over.
function(dil_version_match out prefix)
    set(_n "(0|[1-9][0-9]*)")
    set(_matching "")
    foreach(_v IN LISTS ARGN)
        if(_v MATCHES "^${_n}\\.${_n}\\.${_n}$")
            set(_full "${_v}.0.")
        elseif(_v MATCHES "^${_n}\\.${_n}\\.${_n}\\.${_n}$")
            set(_full "${_v}.")
        else()
            continue()
        endif()
        string(FIND "${_full}" "${prefix}." _at)
        if(_at EQUAL 0)
            list(APPEND _matching "${_v}")
        endif()
    endforeach()
    dil_version_max(_best ${_matching})
    set(${out} "${_best}" PARENT_SCOPE)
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
    dil_version_match(_best "${_prefix}" ${_names})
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
    file(STRINGS "${mark}" _local REGEX "^source local$")
    if(_local)
        return()   # the working tree, installed on purpose: no tag to agree with
    endif()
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

# Makes <root>'s dil/dil_version.h say <version>: the string, three parts when the build is 0, and the
# four numbers.
function(_dil_install_stamp root version)
    string(REPLACE "." ";" _p "${version}.0")
    list(GET _p 0 _major)
    list(GET _p 1 _minor)
    list(GET _p 2 _patch)
    list(GET _p 3 _build)
    set(_string "${_major}.${_minor}.${_patch}")
    if(NOT _build EQUAL 0)
        string(APPEND _string ".${_build}")
    endif()
    file(READ "${root}/dil/dil_version.h" _h)
    foreach(_k MAJOR MINOR PATCH BUILD)
        string(TOLOWER "${_k}" _lk)
        string(REGEX REPLACE "#define DIL_VERSION_${_k} [0-9]+" "#define DIL_VERSION_${_k} ${_${_lk}}" _h "${_h}")
    endforeach()
    string(REGEX REPLACE "#define DIL_VERSION_STRING \"[^\"]*\"" "#define DIL_VERSION_STRING \"${_string}\"" _h "${_h}")
    file(WRITE "${root}/dil/dil_version.h" "${_h}")
endfunction()

# dil_install_ensure(<version> <out_root> [FORCE] [TREE <tree> COMMIT <commit>])
#
# <out_root> gets <DIL_HOME>/<version>, installed: as it was, or made now. One install at a time per
# version (a lock beside the folder); one that waited finds it done. With TREE, a git tree of the
# working tree (dil_install_local) is installed in place of the tag's, and stamped with the version.
function(dil_install_ensure version out_root)
    cmake_parse_arguments(_a "FORCE" "TREE;COMMIT" "" ${ARGN})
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
    if(_a_TREE)
        set(_rc 0)
        set(_commit "${_a_COMMIT}")
        set(_src "${_a_TREE}")
    else()
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" rev-parse -q --verify
                                "refs/tags/${version}^{commit}"
                        RESULT_VARIABLE _rc OUTPUT_VARIABLE _commit ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
        set(_src "${_commit}")
    endif()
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
        "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" archive --format=tar -o "${_tar}" "${_src}" dil)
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
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" ls-tree --name-only "${_src}" -- ${_scripts}
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _have ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REPLACE "\n" ";" _have "${_have}")
    if(_rc EQUAL 0 AND _have)
        _dil_install_run("git archive ${version} (the build scripts)"
            "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}" archive --format=tar -o "${_tar}" "${_src}" ${_have})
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
    if(_a_TREE)
        _dil_install_stamp("${_root}" "${version}")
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
    set(_from "${DIL_INSTALL_REPO}")
    if(DIL_INSTALL_FROM)
        set(_from "${DIL_INSTALL_FROM}")
    endif()
    set(_text "version ${version}\ncommit ${_commit}\ninstalled ${_now}\nfrom ${_from}\n")
    if(DIL_INSTALL_SOURCE)
        string(APPEND _text "source ${DIL_INSTALL_SOURCE}\n")
    endif()
    if(DIL_INSTALL_CHANGED)
        string(APPEND _text "changed yes\n")   # LOCAL: dil/ was not what that commit has
    endif()
    file(WRITE "${_mark}" "${_text}")
    message(STATUS "DIL install: ${version} done (${_root})")
endfunction()

# <out> gets a new empty folder of this run's own, in the system's temporary one.
function(_dil_install_tmp out)
    set(_t "$ENV{TMPDIR}")
    if(CMAKE_HOST_WIN32)
        set(_t "$ENV{TEMP}")
    endif()
    if(_t STREQUAL "")
        set(_t "/tmp")
    endif()
    file(TO_CMAKE_PATH "${_t}" _t)
    string(RANDOM LENGTH 12 _r)
    file(MAKE_DIRECTORY "${_t}/dil-install-${_r}")
    set(${out} "${_t}/dil-install-${_r}" PARENT_SCOPE)
endfunction()

# The install itself in a CMake of its own (this script again, with <args>), so <tmp> is deleted
# whether it worked or not.
function(_dil_install_child tmp)
    set(_defs "")
    if(DIL_HOME)
        list(APPEND _defs "-DDIL_HOME=${DIL_HOME}")
    endif()
    if(FORCE)
        list(APPEND _defs -DFORCE=ON)
    endif()
    execute_process(COMMAND ${ARGN} ${_defs} -P "${CMAKE_CURRENT_FUNCTION_LIST_FILE}" RESULT_VARIABLE _rc)
    file(REMOVE_RECURSE "${tmp}")
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "DIL install: failed (above)")
    endif()
endfunction()

# dil_install_local(<version>): the checkout's working tree, installed as <version>.
#
# What a commit made now would hold, as a git tree: built with a copy of the index and an object folder
# of its own, both temporary, so the checkout's index, refs and objects stay as they are.
function(dil_install_local version)
    dil_install_check_version("${version}")
    string(REPLACE "." ";" _parts "${version}")
    list(REMOVE_AT _parts 0)
    foreach(_p IN LISTS _parts)
        string(LENGTH "${_p}" _len)
        if(_len GREATER 2)
            message(FATAL_ERROR "DIL version \"${version}\": minor, patch and build are each under 100 (dil/dil_version.h)")
        endif()
    endforeach()
    dil_install_home(_home)
    if(EXISTS "${_home}/${version}/installed.txt" AND NOT FORCE)
        message(FATAL_ERROR "DIL ${version} is installed already (${_home}/${version}); ask for a reinstall "
                            "(-Force, --force) to replace it with the working tree")
    endif()
    find_package(Git QUIET)
    if(NOT GIT_EXECUTABLE)
        message(FATAL_ERROR "DIL install: git was not found; installing a checkout takes its files through git")
    endif()
    set(_git "${GIT_EXECUTABLE}" -C "${DIL_INSTALL_REPO}")
    execute_process(COMMAND ${_git} rev-parse --show-toplevel HEAD RESULT_VARIABLE _rc OUTPUT_VARIABLE _said
                    ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    string(REPLACE "\n" ";" _said "${_said}")
    if(NOT _rc EQUAL 0 OR NOT EXISTS "${DIL_INSTALL_REPO}/dil/dil_version.h")
        message(FATAL_ERROR "DIL install: ${DIL_INSTALL_REPO} is not a git checkout of DIL; the working tree is "
                            "installed from one")
    endif()
    list(GET _said 0 _top)
    list(GET _said 1 _commit)
    get_filename_component(_here "${DIL_INSTALL_REPO}" REALPATH)
    get_filename_component(_top "${_top}" REALPATH)
    if(NOT _here STREQUAL _top)
        message(FATAL_ERROR "DIL install: ${DIL_INSTALL_REPO} is inside another git repository (${_top}), not a "
                            "checkout of its own")
    endif()
    foreach(_what index objects)
        execute_process(COMMAND ${_git} rev-parse --git-path ${_what} OUTPUT_VARIABLE _p OUTPUT_STRIP_TRAILING_WHITESPACE)
        get_filename_component(_${_what} "${_p}" ABSOLUTE BASE_DIR "${DIL_INSTALL_REPO}")
    endforeach()

    _dil_install_tmp(_tmp)
    file(MAKE_DIRECTORY "${_tmp}/objects")
    if(EXISTS "${_index}")
        configure_file("${_index}" "${_tmp}/index" COPYONLY)
    endif()
    set(ENV{GIT_INDEX_FILE} "${_tmp}/index")
    set(ENV{GIT_OBJECT_DIRECTORY} "${_tmp}/objects")
    set(ENV{GIT_ALTERNATE_OBJECT_DIRECTORIES} "${_objects}")
    execute_process(COMMAND ${_git} add -A -- . ":(exclude)samples" ":(exclude)tests" ":(exclude)docs"
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
    if(_rc EQUAL 0)
        execute_process(COMMAND ${_git} write-tree RESULT_VARIABLE _rc OUTPUT_VARIABLE _tree ERROR_VARIABLE _out
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
    endif()
    if(NOT _rc EQUAL 0)
        file(REMOVE_RECURSE "${_tmp}")
        message(FATAL_ERROR "DIL install: git could not take the working tree's files:\n${_out}")
    endif()
    execute_process(COMMAND ${_git} rev-parse "${_tree}:dil" OUTPUT_VARIABLE _now ERROR_QUIET)
    execute_process(COMMAND ${_git} rev-parse "HEAD:dil" OUTPUT_VARIABLE _had ERROR_QUIET)
    set(_changed "")
    set(_say "")
    if(NOT _now STREQUAL _had)
        set(_changed -DDIL_INSTALL_CHANGED=ON)
        set(_say ", with its uncommitted changes")
    endif()
    message(STATUS "DIL install: the working tree of ${DIL_INSTALL_REPO}${_say}")
    _dil_install_child("${_tmp}" "${CMAKE_COMMAND}" "-DVERSION=${version}" "-DTREE=${_tree}" "-DCOMMIT=${_commit}"
                       "-DDIL_INSTALL_REPO=${DIL_INSTALL_REPO}" -DDIL_INSTALL_SOURCE=local ${_changed})
endfunction()

# dil_install_github(<version or selector>): the version's tag in DIL_GITHUB_REPO, fetched alone.
function(dil_install_github selector)
    dil_version_selector(_prefix "${selector}")
    find_package(Git QUIET)
    if(NOT GIT_EXECUTABLE)
        message(FATAL_ERROR "DIL install: git was not found; it fetches the version from ${DIL_GITHUB_REPO}")
    endif()
    set(ENV{GIT_TERMINAL_PROMPT} 0)   # a repository that wants a password is an error, not a question
    message(STATUS "DIL install: looking for \"${selector}\" in ${DIL_GITHUB_REPO}")
    execute_process(COMMAND "${GIT_EXECUTABLE}" ls-remote --tags --refs "${DIL_GITHUB_REPO}"
                    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "DIL install: could not read the versions of ${DIL_GITHUB_REPO}:\n${_err}")
    endif()
    string(REGEX MATCHALL "refs/tags/[^\r\n]+" _refs "${_out}")
    set(_names "")
    foreach(_r IN LISTS _refs)
        string(REPLACE "refs/tags/" "" _r "${_r}")
        _dil_install_is_version(_ok "${_r}")
        if(_ok)
            list(APPEND _names "${_r}")
        endif()
    endforeach()
    dil_version_match(_version "${_prefix}" ${_names})
    if(_version STREQUAL "")
        if(_names)
            list(SORT _names COMPARE NATURAL)
            string(REPLACE ";" ", " _names "${_names}")
            set(_there "It has: ${_names}.")
        else()
            set(_there "It has no versions at all yet (no tag like 1.0.0).")
        endif()
        message(FATAL_ERROR "DIL \"${selector}\": no such version in ${DIL_GITHUB_REPO}. ${_there}")
    endif()
    dil_install_home(_home)
    set(_mark "${_home}/${_version}/installed.txt")
    dil_install_dilc(_dilc "${_home}/${_version}")
    if(EXISTS "${_mark}" AND EXISTS "${_dilc}" AND NOT FORCE)
        file(STRINGS "${_mark}" _local REGEX "^source local$")
        if(_local)
            message(FATAL_ERROR "DIL ${_version} is installed already, from a working tree (${_home}/${_version}); ask "
                                "for a reinstall (-Force, --force) to replace it with GitHub's")
        endif()
        message("DIL ${_version} is installed already: ${_home}/${_version}")
        return()
    endif()
    _dil_install_tmp(_tmp)
    execute_process(COMMAND "${GIT_EXECUTABLE}" init -q --bare "${_tmp}/repo" RESULT_VARIABLE _rc ERROR_VARIABLE _err)
    if(_rc EQUAL 0)
        message(STATUS "DIL install: fetching ${_version}")
        execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_tmp}/repo" fetch -q --depth 1 --no-tags "${DIL_GITHUB_REPO}"
                                "refs/tags/${_version}:refs/tags/${_version}"
                        RESULT_VARIABLE _rc ERROR_VARIABLE _err)
    endif()
    if(NOT _rc EQUAL 0)
        file(REMOVE_RECURSE "${_tmp}")
        message(FATAL_ERROR "DIL install: could not fetch ${_version} from ${DIL_GITHUB_REPO}:\n${_err}")
    endif()
    _dil_install_child("${_tmp}" "${CMAKE_COMMAND}" "-DVERSION=${_version}" -DEXACT=ON "-DDIL_INSTALL_REPO=${_tmp}/repo"
                       "-DDIL_INSTALL_FROM=${DIL_GITHUB_REPO}" -DDIL_INSTALL_SOURCE=github)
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
                file(STRINGS "${_home}/${_d}/installed.txt" _local REGEX "^source local$")
                if(_local)
                    string(APPEND _c " (a working tree)")
                endif()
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
                            "[-DLOCAL=ON | -DGITHUB=ON] -P dil-install.cmake\n       cmake -DLIST=ON -P dil-install.cmake")
    elseif(LOCAL AND GITHUB)
        message(FATAL_ERROR "DIL install: LOCAL (the working tree) or GITHUB, not both")
    elseif(LOCAL)
        dil_install_local("${VERSION}")
    elseif(GITHUB)
        dil_install_github("${VERSION}")
    elseif(TREE OR EXACT)
        # This script run by itself (_dil_install_child): the version is settled, what it is made of ready.
        set(_dil_args "")
        if(TREE)
            list(APPEND _dil_args TREE "${TREE}" COMMIT "${COMMIT}")
        endif()
        if(FORCE)
            list(APPEND _dil_args FORCE)
        endif()
        dil_install_ensure("${VERSION}" _dil_root ${_dil_args})
        message("DIL ${VERSION}: ${_dil_root}")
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
