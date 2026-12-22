# Dil::sql's suites on the phone, over Android's own SQLite.
#
# A DIL app (not a test APK: it needs the JNI host and .qry builds an app has)
# that runs a suite on a thread of its own when it starts and writes the
# results to logcat (tag DilTest), ending with "DIL_TEST_EXIT <failures>".
# One variant per suite, each its own package, so they install side by side:
#
#   conformance  tests/qry-sqlite-system/sqlsys_conformance_dtest.cpp, SQLITE system
#   bundled      the same suite on the bundled amalgamation: the reference, and
#                the size the system build is compared with
#   gen          tests/qry-core/qry_gen_dtest.cpp + qry_gen.qry, SQLITE system
#   map          tests/qry-core/qry_map_dtest.cpp + qry_map.qry, SQLITE system
#   upsert       sqlsys_upsert_dtest.cpp + sqlsys_upsert.qry (hand-written upserts
#                dilc rewrites for 3.22), SQLITE system
#
#   .\build.ps1 -Project tests\qry-sqlite-system\devtest -Variant conformance -MinSdk 28 -Install
#   .\tests\qry-sqlite-system\devtest-run.ps1            # all four: build, install, run, read logcat
cmake_minimum_required(VERSION 3.22)
project(sqlsysdevtest CXX C)

get_filename_component(_root "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(DIL_APP_VARIANTS conformance bundled gen map upsert)
include(${_root}/dil/CMakeLists.txt)

set(_qd "${_root}/tests/qry-core")
set(_srcs main.cpp "${_root}/dil/test/dil_test.cpp")
set(_mode system)
set(_queries "")
if(DIL_APP_VARIANT STREQUAL "gen")
    list(APPEND _srcs "${_qd}/qry_gen_dtest.cpp")
    set(_queries QUERIES "${_qd}/qry_gen.qry")
elseif(DIL_APP_VARIANT STREQUAL "map")
    list(APPEND _srcs "${_qd}/qry_map_dtest.cpp")
    set(_queries QUERIES "${_qd}/qry_map.qry")
elseif(DIL_APP_VARIANT STREQUAL "upsert")
    list(APPEND _srcs "${CMAKE_CURRENT_SOURCE_DIR}/../sqlsys_upsert_dtest.cpp")
    set(_queries QUERIES "${CMAKE_CURRENT_SOURCE_DIR}/../sqlsys_upsert.qry")
else()
    list(APPEND _srcs "${CMAKE_CURRENT_SOURCE_DIR}/../sqlsys_conformance_dtest.cpp"
                      "${CMAKE_CURRENT_SOURCE_DIR}/../sqlsys_bench_dtest.cpp")
    if(DIL_APP_VARIANT STREQUAL "bundled")
        set(_mode bundled)
    endif()
endif()

dil_app(
    SOURCES  ${_srcs}
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/devtest.dil
    INCLUDES ${CMAKE_CURRENT_SOURCE_DIR} ${_qd}
    SQL
    SQLITE   ${_mode}
    ${_queries})
