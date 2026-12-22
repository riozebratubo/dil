# Fetching the SQLite amalgamation that dil::sql is built on.
#
# The amalgamation is one 9 MB C file (public domain). DIL carries both pinned
# releases in the repository -- dil/third_party/sqlite (3.51.2) and
# dil/third_party/sqlite-3.22.0 -- so a build needs no network; the download
# below (once, at configure time, from sqlite.org, checked against the hash) is
# only a fallback for a tree that lacks them. A project that keeps its own
# copy -- sqlite3.c and sqlite3.h in a directory of its choosing, named by
# DIL_SQLITE_DIR -- is never fetched for.
#
# Two ways in:
#
#   include(<this file>)  then  dil_fetch_sqlite(<dir>)     from a CMakeLists
#   cmake -DDIR=<dir> -P <this file>                        from a script (the
#                                                           test scripts do)
#
# To move to another version: change all three values together. The hash is of
# the .zip as sqlite.org serves it (`sha256sum`, not the SHA3-256 the download
# page prints).

set(DIL_SQLITE_VERSION "3.51.2")
set(DIL_SQLITE_URL     "https://www.sqlite.org/2026/sqlite-amalgamation-3510200.zip")
set(DIL_SQLITE_SHA256  "6e2a845a493026bdbad0618b2b5a0cf48584faab47384480ed9f592d912f23ec")

# The oldest SQLite an app on Android's own engine can meet (`SQLITE system`): Android 9 (API 28) ships 3.22.0, and this is that release's
# official amalgamation -- its sqlite3.h is byte for byte the one in AOSP's
# external/sqlite at android-9.0.0_r1. dilc checks such an app's queries against
# it and the app's preview runs on it; nothing on a phone links it.
set(DIL_SQLITE_ANDROID_VERSION "3.22.0")
set(DIL_SQLITE_ANDROID_URL     "https://www.sqlite.org/2018/sqlite-amalgamation-3220000.zip")
set(DIL_SQLITE_ANDROID_SHA256  "0db7cb47613475c5060ce47ad24dc73875cddeda4d13196ab3a98b356326ac72")

function(dil_fetch_sqlite dir)
    _dil_fetch_sqlite_zip("${dir}" "${DIL_SQLITE_VERSION}" "${DIL_SQLITE_URL}" "${DIL_SQLITE_SHA256}")
endfunction()

function(dil_fetch_sqlite_android dir)
    _dil_fetch_sqlite_zip("${dir}" "${DIL_SQLITE_ANDROID_VERSION}" "${DIL_SQLITE_ANDROID_URL}"
                          "${DIL_SQLITE_ANDROID_SHA256}")
endfunction()

function(_dil_fetch_sqlite_zip dir version url sha256)
    if(EXISTS "${dir}/sqlite3.c" AND EXISTS "${dir}/sqlite3.h")
        return()   # the usual case: no lock file left beside a tracked dir
    endif()
    # One fetch at a time (configures at once); one that waited finds it fetched.
    get_filename_component(_parent "${dir}" DIRECTORY)
    file(MAKE_DIRECTORY "${_parent}")
    file(LOCK "${dir}.lock" GUARD FUNCTION TIMEOUT 3600)
    if(EXISTS "${dir}/sqlite3.c" AND EXISTS "${dir}/sqlite3.h")
        return()
    endif()

    file(MAKE_DIRECTORY "${dir}")
    set(_zip "${dir}/sqlite-amalgamation.zip")
    set(_tmp "${dir}/unpack")

    message(STATUS "DIL: fetching SQLite ${version} into ${dir}")
    file(DOWNLOAD "${url}" "${_zip}"
         EXPECTED_HASH "SHA256=${sha256}"
         TLS_VERIFY ON
         STATUS _status)
    list(GET _status 0 _code)
    if(NOT _code EQUAL 0)
        list(GET _status 1 _why)
        file(REMOVE "${_zip}")
        message(FATAL_ERROR
            "DIL: could not fetch SQLite (${_why}).\n"
            "  ${url}\n"
            "Download it by hand and put sqlite3.c and sqlite3.h from the zip in\n"
            "  ${dir}\n"
            "or point DIL_SQLITE_DIR at a directory that has them.")
    endif()

    file(REMOVE_RECURSE "${_tmp}")
    file(ARCHIVE_EXTRACT INPUT "${_zip}" DESTINATION "${_tmp}")
    file(GLOB _found "${_tmp}/*/sqlite3.c")
    list(GET _found 0 _c)
    if(NOT _c)
        message(FATAL_ERROR "DIL: the SQLite download has no sqlite3.c in it")
    endif()
    get_filename_component(_from "${_c}" DIRECTORY)
    file(COPY "${_from}/sqlite3.c" "${_from}/sqlite3.h" DESTINATION "${dir}")
    file(REMOVE_RECURSE "${_tmp}")
    file(REMOVE "${_zip}")
endfunction()

# Run as a script: cmake -DDIR=<dir> [-DANDROID_FLOOR=ON] -P fetch_sqlite.cmake
if(CMAKE_SCRIPT_MODE_FILE AND DIR)
    if(ANDROID_FLOOR)
        dil_fetch_sqlite_android("${DIR}")
    else()
        dil_fetch_sqlite("${DIR}")
    endif()
endif()
