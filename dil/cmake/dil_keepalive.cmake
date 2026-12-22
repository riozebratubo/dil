# Opt-in: dil::keepalive, a foreground service that keeps the app up and runs a
# task when content changes (dil/keepalive/dil_keepalive.h).
#
#     dil_app(... KEEP_ALIVE)   Android: dil.DilKeepAlive and its boot receiver in
#                               classes.dex, their manifest entries, JNI_OnLoad;
#                               elsewhere a stub that says it is unavailable
#
# dil_app() strips the word from its arguments and sets DIL_KEEPALIVE, which
# _dil_define_support(), the Android packaging (dil_notify_work.cmake) and the
# preview's nested project read.

# Splits KEEP_ALIVE out of the arguments: <rest> gets everything else.
function(dil_keepalive_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "KEEP_ALIVE")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_KEEPALIVE "${_on}"   PARENT_SCOPE)
    set(${rest}       "${_rest}" PARENT_SCOPE)
endfunction()

function(dil_keepalive_sources root out)
    set(_s "")
    if(DIL_KEEPALIVE)
        if(ANDROID)
            set(_s "${root}/keepalive/dil_keepalive_android.cpp")
        else()
            set(_s "${root}/keepalive/dil_keepalive_none.cpp")
        endif()
    endif()
    set(${out} "${_s}" PARENT_SCOPE)
endfunction()
