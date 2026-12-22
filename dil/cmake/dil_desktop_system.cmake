# Opt-in: four small modules for an app that looks after the desktop it runs on
# (an app's server, first).
#
#     dil_app(... AUTOSTART)       dil::autostart  (dil/autostart/dil_autostart.h): start at login
#     dil_app(... SYSTEM_VOLUME)   dil::volume     (dil/volume/dil_volume.h): master volume and mute
#     dil_app(... SYSTEM_STATS)    dil::sysstats   (dil/sysstats/dil_sysstats.h): CPU, memory, GPU,
#                                                  network, disk, battery
#     dil_app(... NOW_PLAYING)     dil::nowplaying (dil/nowplaying/dil_nowplaying.h): the system's
#                                                  media session
#     dil_app(... TASKBAR_PROGRESS) dil::taskbar_progress (dil/taskbar/dil_taskbar_progress.h) and
#                                                  Dil.taskbarProgress (dilc builtins): a progress
#                                                  bar on the taskbar button / Dock icon / launcher icon
#
# Windows, Linux and macOS each have a backend; Android and iOS get the one that
# says the feature is not there, so an app that names a word still builds for a
# phone. Without the word, a call fails to link with an undefined dil::volume::...
# (and the rest): add the word. A .dil's Dil.taskbarProgress without it is a
# dilc error that says so.
#
# dil_app() strips the words from its arguments and sets DIL_AUTOSTART,
# DIL_SYSVOLUME, DIL_SYSSTATS, DIL_NOWPLAYING and DIL_TASKBAR_PROGRESS, which
# _dil_define_support() and the preview's nested project read.

# Splits the five words out of the arguments: <rest> gets everything else.
function(dil_desktop_system_split_args rest)
    set(_rest "")
    set(_autostart FALSE)
    set(_volume FALSE)
    set(_stats FALSE)
    set(_np FALSE)
    set(_tbp FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "AUTOSTART")
            set(_autostart TRUE)
        elseif(_a STREQUAL "SYSTEM_VOLUME")
            set(_volume TRUE)
        elseif(_a STREQUAL "SYSTEM_STATS")
            set(_stats TRUE)
        elseif(_a STREQUAL "NOW_PLAYING")
            set(_np TRUE)
        elseif(_a STREQUAL "TASKBAR_PROGRESS")
            set(_tbp TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_AUTOSTART  "${_autostart}" PARENT_SCOPE)
    set(DIL_SYSVOLUME  "${_volume}"    PARENT_SCOPE)
    set(DIL_SYSSTATS   "${_stats}"     PARENT_SCOPE)
    set(DIL_NOWPLAYING "${_np}"        PARENT_SCOPE)
    set(DIL_TASKBAR_PROGRESS "${_tbp}" PARENT_SCOPE)
    set(${rest}        "${_rest}"      PARENT_SCOPE)
endfunction()

# Which backend this build takes: win32, linux, macos or none.
function(_dil_desktop_system_backend out)
    if(ANDROID OR (APPLE AND DIL_PLATFORM STREQUAL "ios"))
        set(${out} none PARENT_SCOPE)
    elseif(WIN32)
        set(${out} win32 PARENT_SCOPE)
    elseif(APPLE)
        set(${out} macos PARENT_SCOPE)
    elseif(DIL_PLATFORM STREQUAL "linux")
        set(${out} linux PARENT_SCOPE)
    else()
        set(${out} none PARENT_SCOPE)
    endif()
endfunction()

# The sources and the libraries for the words this build asked for. Windows
# links its import libraries by #pragma comment in each file; macOS needs
# CoreAudio, which the host does not link otherwise (IOKit and AppKit it does).
function(dil_desktop_system_sources root srcs_out libs_out)
    _dil_desktop_system_backend(_b)
    set(_s "")
    set(_l "")
    if(DIL_AUTOSTART)
        list(APPEND _s "${root}/autostart/dil_autostart.cpp")
    endif()
    if(DIL_SYSVOLUME)
        list(APPEND _s "${root}/volume/dil_volume.cpp")
        if(_b STREQUAL "macos")
            list(APPEND _s "${root}/volume/dil_volume_macos.mm")
            list(APPEND _l "-framework CoreAudio")
        else()
            list(APPEND _s "${root}/volume/dil_volume_${_b}.cpp")
        endif()
    endif()
    if(DIL_SYSSTATS)
        if(_b STREQUAL "macos")
            list(APPEND _s "${root}/sysstats/dil_sysstats_macos.mm")
        else()
            list(APPEND _s "${root}/sysstats/dil_sysstats_${_b}.cpp")
        endif()
    endif()
    if(DIL_NOWPLAYING)
        list(APPEND _s "${root}/nowplaying/dil_nowplaying.cpp")
        if(_b STREQUAL "macos")
            list(APPEND _s "${root}/nowplaying/dil_nowplaying_macos.mm")
        else()
            list(APPEND _s "${root}/nowplaying/dil_nowplaying_${_b}.cpp")
        endif()
    endif()
    if(DIL_TASKBAR_PROGRESS)
        list(APPEND _s "${root}/taskbar/dil_taskbar_progress.cpp")
        if(_b STREQUAL "macos")
            list(APPEND _s "${root}/taskbar/dil_taskbar_progress_macos.mm")
        else()
            list(APPEND _s "${root}/taskbar/dil_taskbar_progress_${_b}.cpp")
        endif()
    endif()
    set(${srcs_out} "${_s}" PARENT_SCOPE)
    set(${libs_out} "${_l}" PARENT_SCOPE)
endfunction()

# The .dil side, for a build that asked: dilc's --module taskbar, which lets a
# .dil call Dil.taskbarProgress.* (compiled builtins, so no control file).
# Every platform, a phone's too: there the calls do nothing. `files_var` is
# empty, kept for the shape the other *_controls functions have.
function(dil_desktop_system_controls root files_var args_var)
    set(_f "")
    set(_x "")
    if(DIL_TASKBAR_PROGRESS)
        set(_x --module taskbar)
    endif()
    set(${files_var} "${_f}" PARENT_SCOPE)
    set(${args_var}  "${_x}" PARENT_SCOPE)
endfunction()
