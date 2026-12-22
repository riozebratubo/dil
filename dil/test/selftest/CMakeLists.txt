#
# DIL Test's own suite. A desktop project of its own;
# tests/harness/selftest.ps1 configures, builds and runs it with ctest.
#
#   selftest_pass        every check passing, in every form     -> exit 0
#   selftest_fail        every check failing in a known way     -> expected/*
#   selftest_compat      compat/qtest.h                         -> exit 0
#   selftest_gtest       compat/gtest.h, its own main()         -> exit 0
#   selftest_gtest_fail  gtest failures with streamed messages  -> expected/*
#   selftest_crash       abort() and a null write in a test     -> expected/*
#
# plus the runner's flags: listing, filters, -repeat/-shuffle, the outputs and
# a bad command line. `-DUPDATE_EXPECTED=ON` rewrites expected/ instead of
# comparing (then review the diff).
#
cmake_minimum_required(VERSION 3.20)
project(dil_test_selftest CXX)

get_filename_component(REPO "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
include("${REPO}/dil/test/dil_test.cmake")

option(UPDATE_EXPECTED "rewrite expected/ from this build's output" OFF)

dil_add_test(selftest_pass SOURCES selftest_pass.cpp LABELS selftest)
dil_add_test(selftest_compat SOURCES ${CMAKE_CURRENT_LIST_DIR}/../../convert/compat-tests/selftest_compat.cpp LABELS selftest)
dil_add_test(selftest_gtest SOURCES selftest_gtest.cpp NO_MAIN LABELS selftest)

# These fail on purpose: ctest runs them through check_output.cmake instead.
add_executable(selftest_fail selftest_fail.cpp)
add_executable(selftest_gtest_fail selftest_gtest_fail.cpp)
add_executable(selftest_crash selftest_crash.cpp)
foreach(_t selftest_fail selftest_gtest_fail selftest_crash)
    _dil_test_options(${_t})
    target_link_libraries(${_t} PRIVATE dil_test dil_test_main dil_test_base)
endforeach()

set(_expected "${CMAKE_CURRENT_LIST_DIR}/expected")
set(_check "${CMAKE_CURRENT_LIST_DIR}/check_output.cmake")
set(_update 0)
if(UPDATE_EXPECTED)
    set(_update 1)
endif()

# check(<name> <target> <expected file> <exit code> [ARGS a|b] [OUTPUT file])
function(_check name target expected exit_code)
    cmake_parse_arguments(C "" "ARGS;OUTPUT" "" ${ARGN})
    add_test(NAME ${name}
        COMMAND "${CMAKE_COMMAND}"
            "-DEXE=$<TARGET_FILE:${target}>"
            "-DEMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}"
            "-DARGS=${C_ARGS}"
            "-DEXPECTED=${_expected}/${expected}"
            "-DEXIT=${exit_code}"
            "-DOUTPUT=${C_OUTPUT}"
            "-DUPDATE=${_update}"
            -P "${_check}")
    set_tests_properties(${name} PROPERTIES LABELS "dil;selftest")
endfunction()

set(_out "${CMAKE_CURRENT_BINARY_DIR}/out")
file(MAKE_DIRECTORY "${_out}")

# 23 tests fail, 4 pass, 3 skip: see selftest_fail.cpp.
_check(fail_txt    selftest_fail fail.txt   23)
_check(fail_silent selftest_fail fail_silent.txt 23 ARGS "-silent")
_check(fail_junit  selftest_fail fail.junit.xml 23 ARGS "-o|${_out}/fail.xml,junit" OUTPUT "${_out}/fail.xml")
_check(fail_tap    selftest_fail fail.tap   23 ARGS "-o|tap,${_out}/fail.tap" OUTPUT "${_out}/fail.tap")
_check(fail_json   selftest_fail fail.json  23 ARGS "-o|${_out}/fail.json,json" OUTPUT "${_out}/fail.json")
_check(fail_filter selftest_fail fail_filter.txt 7 ARGS "Fail/compare_*|-Fail/compare_n*|FailRows/*:bad")
_check(fail_v2     selftest_fail fail_v2.txt 1 ARGS "-v2|Fail/xpass|Pass/*")

_check(pass_functions selftest_pass pass_functions.txt 0 ARGS "-functions")
_check(pass_datatags  selftest_pass pass_datatags.txt 0 ARGS "-datatags|Rows/*|-Rows/doubles:neg")
_check(bad_option     selftest_pass bad_option.txt 127 ARGS "-no-such-option")

_check(gtest_fail selftest_gtest_fail gtest_fail.txt 2)
_check(crash_abort selftest_crash crash_abort.txt 1 ARGS "Crash/passes_first|Crash/abort")

# The passing suites again, shuffled and repeated: order and state must not
# matter.
add_test(NAME pass_repeat_shuffle COMMAND selftest_pass -repeat 3 -shuffle -silent)
add_test(NAME compat_repeat_shuffle COMMAND selftest_compat -repeat 3 -shuffle -silent)
set_tests_properties(pass_repeat_shuffle compat_repeat_shuffle PROPERTIES LABELS "dil;selftest")

# A null write: the output names the test (Windows says it with an exception
# code, elsewhere SIGSEGV), and the exit code is not 0.
add_test(NAME crash_segv COMMAND selftest_crash Crash/segv)
set_tests_properties(crash_segv PROPERTIES LABELS "dil;selftest" WILL_FAIL TRUE)
add_test(NAME crash_segv_names_the_test COMMAND selftest_crash Crash/segv)
set_tests_properties(crash_segv_names_the_test PROPERTIES LABELS "dil;selftest"
    PASS_REGULAR_EXPRESSION "FAIL!  : Crash::segv\\(\\) Received a fatal error")
