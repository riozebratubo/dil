# Opt-in Android Java for dil::bt and the system toast.
#
#     dil_app(... BLUETOOTH)       dil::bt (DilBluetooth.java)
#     dil_app(... SYSTEM_TOAST)    dil::toast::system_show() / SystemToast.show
#                                  (DilSystemToast.java)
#
# Each is a dex of its own, embedded in libmain.so as bytes, in an object of
# its own that only the backend references -- so even unflagged it would never
# reach an app that does not use it. The flags are for the build: without one,
# javac and d8 are not run for that Java at all.
#
# Without the flag, an Android app that does use it fails to link with an
# undefined dil::bt::kBluetoothDex or dil::notify::kSystemToastDex: add the
# word to dil_app(). Other platforms are unaffected (their backends need no
# Java), so the flag changes nothing off Android.
#
# dil_app() strips the words from its arguments and sets DIL_BLUETOOTH and
# DIL_SYSTEM_TOAST, which _dil_define_support() reads.

# Splits BLUETOOTH and SYSTEM_TOAST out of the arguments: <rest> gets everything else.
function(dil_bt_toast_split_args rest)
    set(_rest "")
    set(_bt FALSE)
    set(_st FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "BLUETOOTH")
            set(_bt TRUE)
        elseif(_a STREQUAL "SYSTEM_TOAST")
            set(_st TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_BLUETOOTH    "${_bt}"   PARENT_SCOPE)
    set(DIL_SYSTEM_TOAST "${_st}"   PARENT_SCOPE)
    set(${rest}          "${_rest}" PARENT_SCOPE)
endfunction()
