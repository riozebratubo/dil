#
# Runs a DIL Test program and compares what it wrote with a file in expected/.
#
#   cmake -DEXE=<program> [-DARGS=a|b|c] -DEXPECTED=<file> [-DEXIT=<n>]
#         [-DOUTPUT=<file the program writes with -o>] [-DUPDATE=1] -P check_output.cmake
#
# ARGS is '|'-separated. With OUTPUT the file the program wrote is compared,
# otherwise its stdout. EXIT, if given, must be its exit code. UPDATE=1 writes
# the expected file instead of comparing -- then review the diff in git.
#
# What varies from run to run is normalised on both sides: times ("12ms",
# time="0.012", "ms": 1.5) and CRLF line ends.
#

if(NOT EXE OR NOT EXPECTED)
    message(FATAL_ERROR "check_output.cmake needs -DEXE and -DEXPECTED")
endif()

set(_args "")
if(DEFINED ARGS AND NOT ARGS STREQUAL "")
    string(REPLACE "|" ";" _args "${ARGS}")
endif()

if(OUTPUT)
    file(REMOVE "${OUTPUT}")
endif()
execute_process(
    COMMAND ${EMULATOR} "${EXE}" ${_args}
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE  _err
    RESULT_VARIABLE _rc)

if(OUTPUT)
    if(NOT EXISTS "${OUTPUT}")
        message(FATAL_ERROR "${EXE} did not write ${OUTPUT}\n${_out}${_err}")
    endif()
    file(READ "${OUTPUT}" _out)
endif()

function(_normalise text out_var)
    string(REPLACE "\r\n" "\n" text "${text}")
    string(REGEX REPLACE "[0-9]+ms\n" "Nms\n" text "${text}")
    string(REGEX REPLACE "time=\"[0-9.]+\"" "time=\"T\"" text "${text}")
    string(REGEX REPLACE "\"ms\": [0-9.e+-]+" "\"ms\": 0" text "${text}")
    set(${out_var} "${text}" PARENT_SCOPE)
endfunction()

_normalise("${_out}" _got)

if(UPDATE)
    file(WRITE "${EXPECTED}" "${_got}")
    message(STATUS "wrote ${EXPECTED}")
else()
    if(NOT EXISTS "${EXPECTED}")
        message(FATAL_ERROR "no ${EXPECTED}; run with -DUPDATE=1 and review it\n--- output ---\n${_got}")
    endif()
    file(READ "${EXPECTED}" _want)
    _normalise("${_want}" _want)
    if(NOT _got STREQUAL _want)
        get_filename_component(_name "${EXPECTED}" NAME)
        set(_actual "${EXPECTED}.actual")
        file(WRITE "${_actual}" "${_got}")
        message(FATAL_ERROR "${_name}: the output differs from the expected text.\n"
                            "Actual output written to ${_actual}; compare the two.\n"
                            "--- actual ---\n${_got}")
    endif()
endif()

if(DEFINED EXIT AND NOT "${_rc}" STREQUAL "${EXIT}")
    message(FATAL_ERROR "${EXE} exited with ${_rc}, expected ${EXIT}\n${_err}")
endif()
