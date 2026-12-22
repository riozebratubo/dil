# Opt-in: dil::video and the Video element (dil/video/dil_video.h).
#
#     dil_app(... AUDIO VIDEO)
#
# FFmpeg is fetched and built once (dil/video/fetch_ffmpeg.cmake), its shared
# libraries go beside the program, and they are loaded at run time the first
# time a video is asked for: nothing is linked, and an app that never meets a
# video never loads them. VIDEO needs AUDIO, for the sound.
#
# Windows, Linux, the Mac and Android (D92 stage 4); anywhere else a stub says it
# is not available.
#
# dil_app() strips the word from its arguments and sets DIL_VIDEO, which
# _dil_define_support() reads.

include("${CMAKE_CURRENT_LIST_DIR}/../video/fetch_ffmpeg.cmake")

# Splits VIDEO out of the arguments: <rest> gets everything else.
function(dil_video_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "VIDEO")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_VIDEO "${_on}"   PARENT_SCOPE)
    set(${rest}   "${_rest}" PARENT_SCOPE)
endfunction()

# The sources, include directories and definitions, for a build that asked.
function(dil_video_sources root srcs_var inc_var defs_var)
    set(_s "")
    set(_i "")
    set(_d "")
    if(DIL_VIDEO)
        if((WIN32 AND NOT ANDROID) OR ANDROID OR DIL_PLATFORM MATCHES "^(linux|macos|ios)$")
            if(NOT DIL_AUDIO)
                message(FATAL_ERROR "dil_app: VIDEO needs AUDIO as well, for the sound")
            endif()
            dil_fetch_ffmpeg(_prefix)
            list(APPEND _s "${root}/video/dil_ffmpeg.cpp" "${root}/video/dil_video.cpp"
                           "${root}/video/dil_video_item.cpp")
            if(ANDROID)
                # MediaCodec's decoders into an image reader, drawn through GL ES.
                list(APPEND _s "${root}/video/dil_video_mediacodec.cpp")
            elseif(WIN32)
                list(APPEND _s "${root}/video/dil_video_d3d11.cpp")
            elseif(DIL_PLATFORM MATCHES "^(macos|ios)$")
                # VideoToolbox frames drawn through Metal (CoreVideo's texture cache).
                list(APPEND _s "${root}/video/dil_video_videotoolbox.mm")
            else()
                list(APPEND _s "${root}/video/dil_video_vaapi.cpp")
            endif()
            list(APPEND _i "${_prefix}/include")
            list(APPEND _d DIL_VIDEO=1)
        else()
            list(APPEND _s "${root}/video/dil_video_none.cpp")
        endif()
    endif()
    set(${srcs_var} "${_s}" PARENT_SCOPE)
    set(${inc_var}  "${_i}" PARENT_SCOPE)
    set(${defs_var} "${_d}" PARENT_SCOPE)
endfunction()

# FFmpeg's libraries, for dil_shared_libs.txt: on Windows "name<TAB>file" lines,
# on Linux and the Mac one file a line. Nothing without VIDEO.
function(dil_video_beside lines_var)
    set(_lines "")
    if(DIL_VIDEO AND ((WIN32 AND NOT ANDROID) OR ANDROID OR DIL_PLATFORM MATCHES "^(linux|macos|ios)$"))
        dil_fetch_ffmpeg(_prefix)
        file(GLOB _libs "${_prefix}/ship/*")
        foreach(_l IN LISTS _libs)
            if(WIN32 AND NOT ANDROID)
                get_filename_component(_n "${_l}" NAME)
                list(APPEND _lines "${_n}\t${_l}")
            else()
                list(APPEND _lines "${_l}")
            endif()
        endforeach()
    endif()
    set(${lines_var} "${_lines}" PARENT_SCOPE)
endfunction()
