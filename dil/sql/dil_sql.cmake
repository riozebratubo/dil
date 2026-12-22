# dil::sql's build, opt-in.
#
# SQLite is 9 MB of C and a few hundred KB of machine code, and an app that does
# not keep its data in it should pay for none of that. So it is not part of
# dil_support: an app that wants it says so --
#
#     dil_android_app(SOURCES main.cpp DIL main.dil SQL)
#
# -- and gets two more static libraries, dil_sqlite3 (the amalgamation, built
# size-first with the -D list of sqlite_defines.txt) and dil_sql (the C++
# wrapper), linked into the app. The desktop preview gets the same through the
# same keyword: it is built into dil_runtime.dll there, where there is one copy
# of it for the exe and the reloaded screens to share.
#
# Android's own SQLite instead: an Android app that says
#
#     dil_app(... SQL SQLITE system)
#
# links no SQLite at all. dil_sql is built over android.database.sqlite through
# JNI (dil_sql_system.cpp, with DilSql.java as a dex of its own), which needs
# Android 9 (API 28): a lower minSdk is an error at configure time. Its SQL is
# held to 3.22, what Android 9 ships -- dilc checks its .qry files against a
# pinned 3.22.0 and its preview runs on one (DIL_SQLITE_ANDROID_DIR, fetched
# like the other, built with sqlite322_defines.txt, Android 9's own options).
# The keyword reaches here as DIL_SQLITE_MODE, set by dil_app().
#
# Where the amalgamation comes from: DIL_SQLITE_DIR, by default
# dil/third_party/sqlite. If sqlite3.c and sqlite3.h are not there they are
# downloaded once, at configure time, and checked against the hash pinned in
# fetch_sqlite.cmake. A project that keeps its own copy sets DIL_SQLITE_DIR to
# the directory that holds it (-DDIL_SQLITE_DIR=... or set(... CACHE) before
# include()) and is never fetched for.
#
# Included from dil/CMakeLists.txt and from dil/preview/CMakeLists.txt.

include("${CMAKE_CURRENT_LIST_DIR}/fetch_sqlite.cmake")

# Inside a function CMAKE_CURRENT_LIST_DIR is the caller's, so this file's own
# directory is kept here.
set(_DIL_SQL_DIR "${CMAKE_CURRENT_LIST_DIR}")

get_filename_component(_dil_sqlite_default "${CMAKE_CURRENT_LIST_DIR}/../third_party/sqlite" ABSOLUTE)
set(DIL_SQLITE_DIR "${_dil_sqlite_default}" CACHE PATH
    "Directory holding sqlite3.c and sqlite3.h for dil::sql (fetched into it if absent)")
get_filename_component(_dil_sqlite_android_default "${CMAKE_CURRENT_LIST_DIR}/../third_party/sqlite-3.22.0" ABSOLUTE)
set(DIL_SQLITE_ANDROID_DIR "${_dil_sqlite_android_default}" CACHE PATH
    "Directory holding SQLite 3.22.0 (Android 9's), for an `SQLITE system` app's preview (fetched into if absent)")

# Editing the -D list is a reason to configure again.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_DIL_SQL_DIR}/sqlite_defines.txt"
                                                               "${_DIL_SQL_DIR}/sqlite322_defines.txt")

# The -D list, one entry per line of sqlite_defines.txt -- or, with ANDROID, of
# sqlite322_defines.txt, the one the pinned 3.22.0 is built with.
function(dil_sqlite_defines out_var)
    set(_file "${_DIL_SQL_DIR}/sqlite_defines.txt")
    if("${ARGN}" STREQUAL "ANDROID")
        set(_file "${_DIL_SQL_DIR}/sqlite322_defines.txt")
    endif()
    file(STRINGS "${_file}" _lines)
    set(_defs "")
    foreach(_line IN LISTS _lines)
        string(REGEX REPLACE "#.*$" "" _line "${_line}")
        string(STRIP "${_line}" _line)
        if(_line)
            list(APPEND _defs "${_line}")
        endif()
    endforeach()
    set(${out_var} "${_defs}" PARENT_SCOPE)
endfunction()

# The directory with sqlite3.c in it (absolute), fetched into if it has to be.
function(dil_sqlite_dir out_var)
    get_filename_component(_dir "${DIL_SQLITE_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    dil_fetch_sqlite("${_dir}")
    set(${out_var} "${_dir}" PARENT_SCOPE)
endfunction()

# The same for the pinned 3.22.0 (Android 9's).
function(dil_sqlite_android_dir out_var)
    get_filename_component(_dir "${DIL_SQLITE_ANDROID_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    dil_fetch_sqlite_android("${_dir}")
    set(${out_var} "${_dir}" PARENT_SCOPE)
endfunction()

# dil_sqlite_mode_check(<mode> <what>): `bundled` or `system`, and `system` only
# where it can be had -- on Android, with a minSdk of 28 or more. <what> names
# the caller in the message.
function(dil_sqlite_mode_check mode what)
    if(NOT mode STREQUAL "bundled" AND NOT mode STREQUAL "system")
        message(FATAL_ERROR "${what}: SQLITE is `bundled` or `system`, not `${mode}`")
    endif()
    if(mode STREQUAL "system" AND ANDROID)
        set(_level "${ANDROID_PLATFORM_LEVEL}")
        if(NOT _level)
            set(_level "${ANDROID_NATIVE_API_LEVEL}")
        endif()
        if(_level AND _level LESS 28)
            message(FATAL_ERROR
                "${what}: `SQLITE system` runs dil::sql on Android's own SQLite, which needs "
                "Android 9 (API 28); this build's minSdk is ${_level}. Build with -MinSdk 28 "
                "(build.ps1) or more, or drop `SQLITE system` to keep the bundled engine.")
        endif()
    endif()
endfunction()

# dil_add_sql(<target>)
#
# Builds dil::sql and links it into <target>, an Android app's library. The
# wrapper inherits the target's compile settings the way dil_support does, so it
# has to be called after they are set. On Android with DIL_SQLITE_MODE `system`,
# the JNI backend and no SQLite.
function(dil_add_sql target)
    set(_system FALSE)
    if(ANDROID AND DIL_SQLITE_MODE STREQUAL "system")
        set(_system TRUE)
    endif()

    if(NOT _system AND NOT TARGET dil_sqlite3)
        dil_sqlite_dir(_dir)
        dil_sqlite_defines(_defs)
        add_library(dil_sqlite3 STATIC "${_dir}/sqlite3.c")
        target_compile_definitions(dil_sqlite3 PRIVATE ${_defs})
        # -w: the amalgamation is somebody else's code and warns under every
        # flag set there is. The C flags only: -fno-rtti and the like are for the
        # C++ that DIL_SIZE_FLAGS is written for. The unwind tables are the one
        # C++ setting that C needs as well: clang emits them for C on aarch64
        # by default, 140 KB of .eh_frame for a library that never throws and
        # is never unwound through.
        if(DIL_PLATFORM STREQUAL "windows")
            target_compile_options(dil_sqlite3 PRIVATE ${DIL_SIZE_FLAGS_C} -w)
        else()
            target_compile_options(dil_sqlite3 PRIVATE ${DIL_SIZE_FLAGS_C}
                -fno-unwind-tables -fno-asynchronous-unwind-tables -w)
        endif()
        target_include_directories(dil_sqlite3 PUBLIC "${_dir}")
    endif()

    if(NOT TARGET dil_sql)
        # dil_sql_qry.cpp is the runtime under a compiled .qry (dil::sql::qry);
        # it is a member of the archive, so an app that names no .qry links none of it.
        set(_srcs "${DIL_ROOT}/sql/dil_sql.cpp" "${DIL_ROOT}/sql/dil_sql_qry.cpp"
                  "${DIL_ROOT}/sql/dil_sql_qry_async.cpp")
        if(_system)
            list(APPEND _srcs "${DIL_ROOT}/sql/dil_sql_system.cpp")
            # DilSql.java, javac and d8 into a dex carried in this library's own
            # object (as dil::bt's is), loaded from memory by dex_class().
            if(DIL_JAVAC AND DIL_D8 AND DIL_ANDROID_JAR)
                set(_java "${DIL_ROOT}/sql/android/dil/DilSql.java")
                set(_work "${CMAKE_BINARY_DIR}/dil_sql_java")
                set(_cpp  "${_work}/dil_sql_dex.cpp")
                add_custom_command(
                    OUTPUT  "${_cpp}"
                    COMMAND "${CMAKE_COMMAND}" -E remove_directory "${_work}/classes"
                    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_work}/classes"
                    COMMAND "${DIL_JAVAC}" -source 8 -target 8 -Xlint:-options -nowarn
                            -bootclasspath "${DIL_ANDROID_JAR}" -d "${_work}/classes" "${_java}"
                    COMMAND "${CMAKE_COMMAND}" "-DCLASSES=${_work}/classes" "-DD8=${DIL_D8}"
                            "-DJAR=${DIL_ANDROID_JAR}" "-DOUT=${_work}" "-DCPP=${_cpp}"
                            "-DNS=sql" "-DSYMBOL=kSqlDex"
                            -P "${DIL_ROOT}/support/android/dex_to_cpp.cmake"
                    DEPENDS "${_java}" "${DIL_ROOT}/support/android/dex_to_cpp.cmake"
                    COMMENT "DIL: dil::sql's Java, javac and d8 into libmain.so"
                    VERBATIM)
                list(APPEND _srcs "${_cpp}")
            else()
                message(WARNING "dil_add_sql: no JDK (javac/d8) for DilSql.java: an `SQLITE system` "
                                "app built now opens no database")
                list(APPEND _srcs "${DIL_ROOT}/sql/dil_sql_dex_none.cpp")
            endif()
        endif()
        add_library(dil_sql STATIC ${_srcs})
        target_compile_features(dil_sql PUBLIC cxx_std_17)
        target_include_directories(dil_sql PUBLIC "${DIL_INCLUDE_ROOT}")
        if(_system)
            # Everything that sees dil_sql.h sees the same backend: the app, and
            # dil_support (its `Query` element) too.
            target_compile_definitions(dil_sql PUBLIC DIL_SQL_SYSTEM=1)
            if(TARGET dil_support)
                target_compile_definitions(dil_support PRIVATE DIL_SQL_SYSTEM=1)
                # jni_thread(), dex_class(), context().
                target_link_libraries(dil_sql PUBLIC dil_support)
            endif()
        else()
            target_link_libraries(dil_sql PUBLIC dil_sqlite3)
        endif()

        foreach(_prop COMPILE_OPTIONS COMPILE_DEFINITIONS INCLUDE_DIRECTORIES)
            get_target_property(_v ${target} ${_prop})
            if(_v)
                set_property(TARGET dil_sql APPEND PROPERTY ${_prop} ${_v})
            endif()
        endforeach()
    endif()

    target_link_libraries(${target} PRIVATE dil_sql)
endfunction()
