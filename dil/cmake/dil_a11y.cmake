# Opt-in accessibility: nothing of it is built or run unless an app asks.
#
#     dil_app(... ACCESSIBILITY)
#
# With it, every element that writes Accessible.* -- the shipped controls do,
# for their role, name and state -- carries a dil::AccessibleAttached, and the
# host bridges the tree to the platform's screen reader: TalkBack (Android,
# dil/support/android/dil/DilAccessView.java), UI Automation (Windows,
# dil_win32_uia.cpp), NSAccessibility (macOS), UIAccessibility (iOS) and AT-SPI2
# (Linux, dil/support/linux/dil_a11y_atspi.cpp, for Orca). Even then the tree
# is only walked while a screen reader is actually running.
#
# Without it, dilc (no --accessibility) leaves every Accessible.* out -- an
# app's own with a warning, the controls' silently -- the hosts never call a
# bridge, and the bridges are not compiled in: no Java class in the dex, no
# UIA provider, no ObjC accessibility classes. The preview and dil::test follow
# the same flag, so what they find by role:/name: is what the app ships.
#
# dil_app() strips the word from its arguments and sets DIL_ACCESSIBILITY,
# which dil_add_ui() (dilc's arguments), _dil_define_support() (the bridges'
# sources), _dil_notify_work_flags() (DIL_ACCESSIBILITY=1 for the hosts) and
# the preview read. dil_add_test(... ACCESSIBILITY) asks the same for a test.

# Splits ACCESSIBILITY out of the arguments: <rest> gets everything else.
function(dil_a11y_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "ACCESSIBILITY")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_ACCESSIBILITY "${_on}"  PARENT_SCOPE)
    set(${rest}           "${_rest}" PARENT_SCOPE)
endfunction()

# dilc's argument for it: --accessibility, or nothing.
function(dil_a11y_dilc_args out)
    if(DIL_ACCESSIBILITY)
        set(${out} --accessibility PARENT_SCOPE)
    else()
        set(${out} "" PARENT_SCOPE)
    endif()
endfunction()

# Takes the platform bridges out of <srcs_var> when accessibility is off.
function(dil_a11y_filter_sources srcs_var)
    if(DIL_ACCESSIBILITY)
        return()
    endif()
    set(_s "${${srcs_var}}")
    list(FILTER _s EXCLUDE REGEX "(dil_win32_uia\\.cpp|dil_a11y_cocoa\\.mm|dil_a11y_uikit\\.mm|dil_a11y_atspi\\.cpp|DilAccessView\\.java)$")
    set(${srcs_var} "${_s}" PARENT_SCOPE)
endfunction()
