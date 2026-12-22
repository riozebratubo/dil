# Three dil_app() options that are about the shipped app rather than any module:
#
#     dil_app(... TRANSLATIONS i18n/fr.po i18n/pt_BR.po)
#     dil_app(... TARGET_SDK 35)
#     dil_app(... DEMANGLER)
#
# TRANSLATIONS: each .po becomes a catalog compiled into the app (`dilc
# --compile-catalog`, dil/README.md "Translations"), a table that registers
# itself with dil::i18n when the app starts. A language that is not listed
# costs nothing. The values run up to the next dil_app() keyword (a word in
# capitals). The preview does not get them: it shows the source text.
#
# TARGET_SDK (Android): the API level the APK targets, written to
# gen/dil_target_sdk.txt for build.ps1, which hands it to aapt2 as
# --target-sdk-version and links against that platform's android.jar when it
# is installed. Without it -- and without build.ps1 -TargetSdk, which wins --
# the newest platform installed on the machine is used, as before. Ignored on
# the other platforms.
#
# DEMANGLER (Android release): keep libc++abi's demangler (~60 KB). A release
# build links dil/app/dil_no_demangler.cpp instead, so an uncaught exception
# from inside libc++ is reported with its mangled type name
# ("St12length_error" rather than "std::length_error"). Say DEMANGLER when
# readable names in such a crash are worth the size. Debug builds always keep
# it; the other platforms are not affected.
#
# dil_app() takes all three out of its arguments first, as it does LINT and AUDIO.

# Splits TRANSLATIONS <po...>, TARGET_SDK <n> and DEMANGLER out of the
# arguments: <rest> gets everything else, with the compiled catalogs added to
# SOURCES; DIL_APP_DEMANGLER is set in the caller.
function(dil_app_extras_split_args rest)
    set(_rest "")
    set(_pos "")
    set(_sdk "")
    set(_mode "")
    set(_demangler OFF)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "DEMANGLER")
            set(_demangler ON)
            set(_mode "")
            continue()
        elseif(_a STREQUAL "TRANSLATIONS")
            set(_mode "po")
            continue()
        elseif(_a STREQUAL "TARGET_SDK")
            set(_mode "sdk")
            continue()
        endif()
        if(_mode STREQUAL "po" AND NOT _a MATCHES "^[A-Z][A-Z0-9_]*$")
            list(APPEND _pos "${_a}")
            continue()
        elseif(_mode STREQUAL "sdk")
            if(NOT _a MATCHES "^[0-9]+$")
                message(FATAL_ERROR "dil_app(): TARGET_SDK takes an API level (35, say), not '${_a}'")
            endif()
            set(_sdk "${_a}")
            set(_mode "")
            continue()
        endif()
        set(_mode "")
        list(APPEND _rest "${_a}")
    endforeach()
    if(_mode STREQUAL "sdk")
        message(FATAL_ERROR "dil_app(): TARGET_SDK needs an API level after it")
    endif()

    # The catalogs: one custom command a .po, its .catalog.cpp into SOURCES.
    set(_catalogs "")
    if(_pos)
        set(_gen "${CMAKE_BINARY_DIR}/gen/catalogs")
        foreach(_po IN LISTS _pos)
            get_filename_component(_abs "${_po}" ABSOLUTE)
            if(NOT EXISTS "${_abs}")
                message(FATAL_ERROR "dil_app(): TRANSLATIONS names ${_po}, which does not exist")
            endif()
            # dilc names the output after the file's stem (pt.BR.po -> pt.BR):
            # NAME_WLE, not NAME_WE, so the OUTPUT is the file dilc writes.
            get_filename_component(_lang "${_abs}" NAME_WLE)
            set(_cpp "${_gen}/${_lang}.catalog.cpp")
            # Two .po files of one stem (fr/app.po and de/app.po) would both be
            # <stem>.catalog.cpp, one quietly replacing the other (dilc review
            # 2026-10-19): one language a file name.
            if(_cpp IN_LIST _catalogs)
                message(FATAL_ERROR "dil_app(): TRANSLATIONS has two files named ${_lang}.po "
                                    "(the second is ${_po}); both would compile to ${_lang}.catalog.cpp "
                                    "-- name each .po after its language")
            endif()
            set(_deps "${_abs}" "${DILC_EXE}")
            if(TARGET dilc_host)
                list(APPEND _deps dilc_host)
            endif()
            add_custom_command(
                OUTPUT  "${_cpp}"
                COMMAND "${DILC_EXE}" --compile-catalog "${_abs}" -o "${_gen}"
                DEPENDS ${_deps}
                COMMENT "dilc ${_lang}.po (catalog)"
                VERBATIM)
            list(APPEND _catalogs "${_cpp}")
        endforeach()
        # Into SOURCES: after the keyword when there is one, else a SOURCES of their own.
        list(FIND _rest "SOURCES" _at)
        if(_at GREATER -1)
            math(EXPR _at "${_at} + 1")
            list(INSERT _rest ${_at} ${_catalogs})
        else()
            list(APPEND _rest SOURCES ${_catalogs})
        endif()
    endif()

    # build.ps1 reads the file after configuring; a project that stops saying
    # TARGET_SDK must not leave a stale one behind.
    if(ANDROID)
        set(_sdk_file "${CMAKE_BINARY_DIR}/gen/dil_target_sdk.txt")
        if(_sdk)
            file(WRITE "${_sdk_file}" "${_sdk}\n")
        elseif(EXISTS "${_sdk_file}")
            file(REMOVE "${_sdk_file}")
        endif()
    endif()

    set(DIL_APP_DEMANGLER ${_demangler} PARENT_SCOPE)
    set(DIL_TRANSLATION_CATALOGS "${_catalogs}" PARENT_SCOPE)
    set(${rest} "${_rest}" PARENT_SCOPE)
endfunction()

# dil_ship(<name> <dir>): a folder the app needs beside its executable when it
# runs -- programs it starts, data it reads from where it is installed rather
# than from its files dir. Called after dil_app():
#
#     dil_app(...)
#     dil_ship(plugins ${CMAKE_BINARY_DIR}/plugins)
#
# <dir> may not exist yet: what fills it is usually built (give `main` a
# dependency on those targets). Its contents are copied, recursively, to
# <name> in the shipped app: beside the .exe in out\<app>-win64 (build-windows.ps1),
# beside the binary in out/<app>-linux-<arch> (build-linux.sh), and to
# Contents/Resources/<name> in the macOS bundle, right after the build. The
# Windows and Linux scripts read gen/dil_ship.txt ("name<TAB>dir" a line);
# dil_app() empties it, so a folder no longer shipped is not left listed.
# Not on Android or iOS, whose packages hold no free-standing folders.
function(dil_ship name dir)
    if(ANDROID OR (APPLE AND DIL_PLATFORM STREQUAL "ios"))
        return()
    endif()
    get_filename_component(_dir "${dir}" ABSOLUTE)
    file(APPEND "${CMAKE_BINARY_DIR}/gen/dil_ship.txt" "${name}\t${_dir}\n")
    if(APPLE AND TARGET main)
        add_custom_command(TARGET main POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_dir}"
            COMMAND ${CMAKE_COMMAND} -E copy_directory "${_dir}"
                    "$<TARGET_BUNDLE_CONTENT_DIR:main>/Resources/${name}"
            COMMENT "Shipping ${name} in the bundle"
            VERBATIM)
    endif()
endfunction()
