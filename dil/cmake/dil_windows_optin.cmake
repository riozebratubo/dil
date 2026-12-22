# Opt-in parts of the Windows host (2026-11-16): what every app used to carry
# whether it used it or not.
#
#     dil_app(... OPENGL_FALLBACK)   the OpenGL renderer beside Direct3D 11: what
#                                    `--renderer gl` picks, and what the window
#                                    falls back to when Direct3D 11 cannot start.
#                                    Without it Direct3D 11 (its WARP software
#                                    device where there is no GPU) is all there is.
#     dil_app(... CAMERA)            dil::platform::capture_photo() (dil_pick.h):
#                                    the Media Foundation capture.
#     dil_app(... SHARE)             dil::platform::share_file() / share_files() /
#                                    share_text(): the system's share UI.
#     dil_app(... KEY_DEBOUNCE [ms]) a worn key switch's bounce is dropped: a press
#                                    of a key that starts within <ms> (default 40,
#                                    1-500) of that key's release is not a press (nor
#                                    is its release). KEY_DEBOUNCE 25: 25 ms.
#                                    No finger lifts and presses again that fast;
#                                    a chattering switch does (an app,
#                                    2026-11-21: Right again 17 ms after its
#                                    release, held 13 ms -- two pictures on one press).
#     dil_app(... GLYPH_SMOOTHING UNHINTED|GASP)
#                                    under DirectWrite text (font::set_raster DWrite /
#                                    DWriteClearType), which faces are smoothed up and
#                                    down as well as across instead of GDI-classic's
#                                    rows (font::set_smoothing, dil_font.h). UNHINTED:
#                                    TrueType faces with no hinting -- icon fonts such
#                                    as Segoe Fluent Icons. GASP: those, and every face
#                                    at the sizes its 'gasp' table asks for it (Segoe UI
#                                    above 19 px). Stb's glyphs are not touched.
#     dil_app(... HYBRID_CRT)        the C library from Windows' own ucrtbase.dll
#                                    instead of a copy in the exe (about 180 KB less
#                                    for an app, 2026-11-22). The compiler's part
#                                    (vcruntime: exceptions' tables, memcpy, startup)
#                                    stays static, so nothing is installed beside the
#                                    exe still: the UCRT is part of Windows 10 and
#                                    later (Windows 7/8.1 only with its update,
#                                    KB2999226). Only the link changes -- the objects
#                                    are the /MT ones -- so dil_support and the
#                                    shared support keys are the same either way.
#
# Without the word the function is still there and answers as it does on a host
# that has none: can_capture_photo() is false, a share returns false.
#
# Windows only: on the other platforms the words are taken and change nothing
# (the camera and the share sheet are part of those hosts). The cache option
# DIL_WINDOWS_OPENGL=ON turns OPENGL_FALLBACK on for every app of a build tree:
# what the suites that compare the two renderers configure with.
#
# dil_app() strips the words from its arguments and sets DIL_OPENGL_FALLBACK,
# DIL_CAMERA, DIL_SHARE and DIL_KEY_DEBOUNCE, which _dil_app_windows() turns into
# definitions (DIL_NO_GL, DIL_CAMERA=1, DIL_SHARE=1, DIL_KEY_DEBOUNCE=<ms>) the host
# and dil_support compile with.

option(DIL_WINDOWS_OPENGL "Windows: link the OpenGL renderer into every app (as OPENGL_FALLBACK)" OFF)

function(dil_windows_optin_split_args rest)
    set(_rest "")
    set(_gl FALSE)
    set(_camera FALSE)
    set(_share FALSE)
    set(_debounce 0)
    set(_take_ms FALSE)   # the word before was KEY_DEBOUNCE: a number here is its interval
    set(_smooth 0)        # GLYPH_SMOOTHING: 1 UNHINTED, 2 GASP
    set(_take_smooth FALSE)
    set(_hybrid FALSE)
    foreach(_a IN LISTS ARGN)
        if(_take_smooth)
            set(_take_smooth FALSE)
            if(_a STREQUAL "UNHINTED")
                set(_smooth 1)
            elseif(_a STREQUAL "GASP")
                set(_smooth 2)
            else()
                message(FATAL_ERROR "dil_app: GLYPH_SMOOTHING ${_a}: UNHINTED or GASP")
            endif()
            continue()
        endif()
        if(_take_ms AND _a MATCHES "^[0-9]+$")
            set(_take_ms FALSE)
            if(_a LESS 1 OR _a GREATER 500)
                message(FATAL_ERROR "dil_app: KEY_DEBOUNCE ${_a}: the interval is in milliseconds, 1 to 500")
            endif()
            set(_debounce ${_a})
            continue()
        endif()
        set(_take_ms FALSE)
        if(_a STREQUAL "OPENGL_FALLBACK")
            set(_gl TRUE)
        elseif(_a STREQUAL "CAMERA")
            set(_camera TRUE)
        elseif(_a STREQUAL "SHARE")
            set(_share TRUE)
        elseif(_a STREQUAL "KEY_DEBOUNCE")
            set(_debounce 40)
            set(_take_ms TRUE)
        elseif(_a STREQUAL "GLYPH_SMOOTHING")
            set(_take_smooth TRUE)
        elseif(_a STREQUAL "HYBRID_CRT")
            set(_hybrid TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    if(_take_smooth)
        message(FATAL_ERROR "dil_app: GLYPH_SMOOTHING needs UNHINTED or GASP after it")
    endif()
    if(DIL_WINDOWS_OPENGL)
        set(_gl TRUE)
    endif()
    set(DIL_GLYPH_SMOOTHING "${_smooth}" PARENT_SCOPE)
    set(DIL_OPENGL_FALLBACK "${_gl}"     PARENT_SCOPE)
    set(DIL_CAMERA          "${_camera}" PARENT_SCOPE)
    set(DIL_SHARE           "${_share}"  PARENT_SCOPE)
    set(DIL_KEY_DEBOUNCE    "${_debounce}" PARENT_SCOPE)
    set(DIL_HYBRID_CRT      "${_hybrid}" PARENT_SCOPE)
    set(${rest}             "${_rest}"   PARENT_SCOPE)
endfunction()

# HYBRID_CRT: <target> links the UCRT's import library (ucrtbase.dll) in place of
# the static libucrt.lib its /MT objects ask for; vcruntime and the STL stay static.
function(dil_windows_hybrid_crt target)
    if(NOT DIL_HYBRID_CRT)
        return()
    endif()
    # Only the release static CRT has a counterpart in Windows: the debug one
    # (ucrtbased.dll) comes with Visual Studio, not with the system.
    get_target_property(_rt ${target} MSVC_RUNTIME_LIBRARY)
    if(NOT _rt)
        set(_rt "${CMAKE_MSVC_RUNTIME_LIBRARY}")
    endif()
    if(NOT _rt STREQUAL "MultiThreaded")
        message(WARNING "dil_app: HYBRID_CRT needs the static release CRT (MultiThreaded), "
                        "this build has '${_rt}': left as it is")
        return()
    endif()
    target_link_options(${target} PRIVATE /NODEFAULTLIB:libucrt.lib)
    target_link_libraries(${target} PRIVATE ucrt.lib)
endfunction()

# The definitions for a Windows app, appended to <defs_var>.
function(dil_windows_optin_definitions defs_var)
    set(_d "${${defs_var}}")
    if(NOT DIL_OPENGL_FALLBACK)
        list(APPEND _d DIL_NO_GL=1)
    endif()
    if(DIL_CAMERA)
        list(APPEND _d DIL_CAMERA=1)
    endif()
    if(DIL_SHARE)
        list(APPEND _d DIL_SHARE=1)
    endif()
    if(DIL_KEY_DEBOUNCE)
        list(APPEND _d DIL_KEY_DEBOUNCE=${DIL_KEY_DEBOUNCE})
    endif()
    if(DIL_GLYPH_SMOOTHING)
        list(APPEND _d DIL_GLYPH_SMOOTHING=${DIL_GLYPH_SMOOTHING})
    endif()
    set(${defs_var} "${_d}" PARENT_SCOPE)
endfunction()
