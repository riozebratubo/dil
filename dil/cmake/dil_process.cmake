# Opt-in: dil::process, starting programs.
#
#     dil_app(... PROCESS)      dil::process (dil/process/dil_process.h) and the
#                               `Process { }` element (controls/common/process.dil)
#
# Desktop only (Windows, Linux, macOS): an Android or iOS app cannot start
# programs, so there the word changes nothing and nothing is compiled. Without
# the word, a desktop app that writes `Process { }` or calls dil::process fails
# to link with an undefined dil::process::Process::start: add PROCESS.
#
# dil_app() strips the word from its arguments and sets DIL_PROCESS, which
# _dil_define_support() reads.

# Splits PROCESS out of the arguments: <rest> gets everything else.
function(dil_process_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "PROCESS")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_PROCESS "${_on}"   PARENT_SCOPE)
    set(${rest}     "${_rest}" PARENT_SCOPE)
endfunction()

# The sources, for a desktop build that asked; nothing otherwise.
function(dil_process_sources root out)
    set(_s "")
    if(DIL_PROCESS AND NOT ANDROID AND NOT (APPLE AND DIL_PLATFORM STREQUAL "ios"))
        set(_s "${root}/process/dil_process.cpp" "${root}/process/dil_process_object.cpp")
    endif()
    set(${out} "${_s}" PARENT_SCOPE)
endfunction()
