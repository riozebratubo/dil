# Opt-in: dil::tray, an icon in the desktop's system tray (dil/tray/dil_tray.h).
#
#     dil_app(... SYSTEM_TRAY)   dil::tray and the `SystemTrayIcon { }` element
#                                (controls/tray/system_tray_icon.dil)
#
# Windows (Shell_NotifyIcon), Linux (StatusNotifierItem + dbusmenu over DIL's own
# D-Bus client) and macOS (NSStatusItem). Android and iOS get a stub that says
# the tray is unavailable. Without the word an app that uses it fails to link
# with an undefined dil::tray::... or dil::TrayIconClient: add SYSTEM_TRAY.
#
# dil_app() strips the word from its arguments and sets DIL_TRAY, which
# _dil_define_support() and the preview's nested project read.

# Splits SYSTEM_TRAY out of the arguments: <rest> gets everything else.
function(dil_tray_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "SYSTEM_TRAY")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_TRAY "${_on}"   PARENT_SCOPE)
    set(${rest}  "${_rest}" PARENT_SCOPE)
endfunction()

# The sources for the platform being built, for a build that asked.
function(dil_tray_sources root out)
    set(_s "")
    if(DIL_TRAY)
        list(APPEND _s "${root}/tray/dil_tray.cpp" "${root}/tray/dil_tray_object.cpp")
        if(ANDROID OR (APPLE AND DIL_PLATFORM STREQUAL "ios"))
            list(APPEND _s "${root}/tray/dil_tray_none.cpp")
        elseif(WIN32)
            list(APPEND _s "${root}/tray/dil_tray_win32.cpp")
        elseif(APPLE)
            list(APPEND _s "${root}/tray/dil_tray_macos.mm")
        elseif(DIL_PLATFORM STREQUAL "linux")
            list(APPEND _s "${root}/tray/dil_tray_linux.cpp")
        else()
            list(APPEND _s "${root}/tray/dil_tray_none.cpp")
        endif()
    endif()
    set(${out} "${_s}" PARENT_SCOPE)
endfunction()

# The element, for a build that asked: controls/tray/system_tray_icon.dil (its
# own folder, like controls/inbound, so an app without SYSTEM_TRAY compiles none
# of it and links no dil::tray).
function(dil_tray_controls root files_var args_var)
    set(_f "")
    set(_x "")
    if(DIL_TRAY)
        set(_f "${root}/controls/tray/system_tray_icon.dil")
        # dilc looks for a control in controls/<module>/ only when told so.
        set(_x --module tray)
    endif()
    set(${files_var} "${_f}" PARENT_SCOPE)
    set(${args_var}  "${_x}" PARENT_SCOPE)
endfunction()
