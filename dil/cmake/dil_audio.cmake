# Opt-in audio: none of it is linked unless an app asks.
#
#     dil_app(... AUDIO)                      # WAV playback: Audio, MediaPlayer, SoundEffect
#     dil_app(... AUDIO mp3 ogg flac record)  # and the formats, and the microphone
#
# AUDIO       dil::audio (dil/audio): the streams, the mixer, Player, Clip, WAV,
#             and the elements in dil/controls/audio (dilc --module audio)
#   mp3       minimp3 (dil/third_party/audio/minimp3*.h)
#   ogg       stb_vorbis (Ogg Vorbis)
#   flac      dr_flac (FLAC, native and in Ogg)
#   record    dil::audio::In and Recorder, AudioRecorder; RECORD_AUDIO in the
#             Android manifest
#   opensl    an OpenSL ES backend for Android 7 (API 24/25), used when AAudio
#             is not there; without it Android 7 has no sound
#   opus      Ogg Opus: Player/Clip play .opus, and dil::audio::encode_opus
#             (dil_audio_codec.h) writes it -- libopus 1.5.2, vendored in
#             dil/third_party/opus (BSD), the plain-C float build
#   mp3enc    dil::audio::encode_mp3 -- shine 3.1.1, vendored in
#             dil/third_party/shine (LGPL-2.0)
#
# dil_app() strips these from its arguments and sets DIL_AUDIO and
# DIL_AUDIO_FEATURES, which _dil_define_support() and the preview's nested
# project read through dil_audio_sources().

set(DIL_AUDIO_FEATURES_KNOWN mp3 ogg flac record opensl opus mp3enc)

# The vendored codecs, each a static library made once per project.
# libopus: what its own CMake sets for a portable float build -- OPUS_BUILD,
# alloca for stack arrays, lrintf where the C library has it -- and its private
# include directories; dil_audio_opus.cpp sees include/ through the target.
function(_dil_audio_opus_target root)
    if(TARGET dil_opus)
        return()
    endif()
    set(_o "${root}/third_party/opus")
    include("${_o}/sources.cmake")
    add_library(dil_opus STATIC ${DIL_OPUS_SOURCES})
    target_include_directories(dil_opus PUBLIC "${_o}/include"
                               PRIVATE "${_o}" "${_o}/celt" "${_o}/silk" "${_o}/silk/float")
    target_compile_definitions(dil_opus PRIVATE OPUS_BUILD USE_ALLOCA)
    if(NOT MSVC)
        target_compile_definitions(dil_opus PRIVATE HAVE_LRINTF HAVE_LRINT)
        target_compile_options(dil_opus PRIVATE -w)
    else()
        target_compile_options(dil_opus PRIVATE /w)
    endif()
    set_target_properties(dil_opus PROPERTIES POSITION_INDEPENDENT_CODE ON)
endfunction()

function(_dil_audio_shine_target root)
    if(TARGET dil_shine)
        return()
    endif()
    set(_m "${root}/third_party/shine")
    include("${_m}/sources.cmake")
    add_library(dil_shine STATIC ${DIL_SHINE_SOURCES})
    target_include_directories(dil_shine PUBLIC "${_m}")
    if(NOT MSVC)
        target_compile_options(dil_shine PRIVATE -w)
    else()
        # shine marks a few parameters __attribute__((unused)), GCC's spelling.
        target_compile_options(dil_shine PRIVATE /w)
        target_compile_options(dil_shine PRIVATE "/FI${root}/audio/dil_shine_compat.h")
    endif()
    set_target_properties(dil_shine PROPERTIES POSITION_INDEPENDENT_CODE ON)
endfunction()

# Splits AUDIO and its words out of the arguments: <rest> gets everything else.
function(dil_audio_split_args rest)
    set(_rest "")
    set(_mode "")
    set(_on FALSE)
    set(_feat "")
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "AUDIO")
            set(_mode "AUDIO")
            set(_on TRUE)
        elseif(_a MATCHES "^[A-Z][A-Z_0-9]+$")
            set(_mode "")
            list(APPEND _rest "${_a}")
        elseif(_mode STREQUAL "AUDIO")
            if(NOT _a IN_LIST DIL_AUDIO_FEATURES_KNOWN)
                message(FATAL_ERROR "dil_app(): AUDIO knows ${DIL_AUDIO_FEATURES_KNOWN}, not '${_a}'")
            endif()
            list(APPEND _feat "${_a}")
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_AUDIO          "${_on}"   PARENT_SCOPE)
    set(DIL_AUDIO_FEATURES "${_feat}" PARENT_SCOPE)
    set(${rest}            "${_rest}" PARENT_SCOPE)
endfunction()

# What DIL_AUDIO / DIL_AUDIO_FEATURES ask for, `root` being the dil/ directory,
# for the platform being built (ANDROID, WIN32, DIL_PLATFORM):
#   srcs   dil::audio's sources, for dil_support / dil_runtime
#   defs   compile definitions (DIL_AUDIO=1, DIL_AUDIO_MP3=1, ...)
#   libs   libraries to link (frameworks on Apple, OpenSLES with opensl)
function(dil_audio_sources root srcs_var defs_var libs_var)
    set(_s "")
    set(_d "")
    set(_l "")
    if(DIL_AUDIO)
        set(_a "${root}/audio")
        list(APPEND _d DIL_AUDIO=1)
        list(APPEND _s "${_a}/dil_audio.cpp" "${_a}/dil_audio_mix.cpp" "${_a}/dil_audio_decode.cpp"
                       "${_a}/dil_audio_player.cpp" "${_a}/dil_audio_clip.cpp" "${_a}/dil_audio_objects.cpp"
                       "${_a}/dil_audio_codec.cpp")
        if("opus" IN_LIST DIL_AUDIO_FEATURES)
            list(APPEND _d DIL_AUDIO_OPUS=1)
            list(APPEND _s "${_a}/dil_audio_opus.cpp")
            _dil_audio_opus_target("${root}")
            list(APPEND _l dil_opus)
        endif()
        if("mp3enc" IN_LIST DIL_AUDIO_FEATURES)
            list(APPEND _d DIL_AUDIO_MP3ENC=1)
            list(APPEND _s "${_a}/dil_audio_mp3enc.cpp")
            _dil_audio_shine_target("${root}")
            list(APPEND _l dil_shine)
        endif()
        if("mp3" IN_LIST DIL_AUDIO_FEATURES)
            list(APPEND _d DIL_AUDIO_MP3=1)
            list(APPEND _s "${_a}/dil_audio_mp3.cpp")
        endif()
        if("ogg" IN_LIST DIL_AUDIO_FEATURES)
            list(APPEND _d DIL_AUDIO_OGG=1)
            list(APPEND _s "${_a}/dil_audio_ogg.cpp")
        endif()
        if("flac" IN_LIST DIL_AUDIO_FEATURES)
            list(APPEND _d DIL_AUDIO_FLAC=1)
            list(APPEND _s "${_a}/dil_audio_flac.cpp")
        endif()
        if("record" IN_LIST DIL_AUDIO_FEATURES)
            list(APPEND _d DIL_AUDIO_RECORD=1)
            list(APPEND _s "${_a}/dil_audio_record.cpp")
        endif()

        if(ANDROID)
            # AAudio, dlopen'd (API 26+); OpenSL ES behind it with opensl. Focus
            # through dil/audio/android/DilAudioFocus.java, embedded (see
            # _dil_define_support()).
            list(APPEND _s "${_a}/dil_audio_aaudio.cpp" "${_a}/dil_audio_focus_android.cpp")
            if("opensl" IN_LIST DIL_AUDIO_FEATURES)
                list(APPEND _d DIL_AUDIO_OPENSL=1)
                list(APPEND _s "${_a}/dil_audio_opensl.cpp")
                list(APPEND _l OpenSLES)
            endif()
        elseif(WIN32)
            list(APPEND _s "${_a}/dil_audio_win32.cpp" "${_a}/dil_audio_focus_none.cpp")
        elseif(DIL_PLATFORM STREQUAL "ios" OR (APPLE AND DIL_PLATFORM STREQUAL "ios"))
            list(APPEND _s "${_a}/dil_audio_apple.mm")
            list(APPEND _l "-framework AudioToolbox" "-framework AVFoundation")
        elseif(APPLE)
            list(APPEND _s "${_a}/dil_audio_apple.mm" "${_a}/dil_audio_focus_none.cpp")
            list(APPEND _l "-framework AudioToolbox" "-framework CoreAudio")
        elseif(DIL_PLATFORM STREQUAL "linux" OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
            list(APPEND _s "${_a}/dil_audio_linux.cpp" "${_a}/dil_audio_focus_none.cpp")
            # PipeWire's and SPA's headers live in versioned include directories, in the sysroot
            # (tools/linux/make-sysroot.py) or, for a native build, under /usr.
            if(DIL_LINUX_SYSROOT)
                set(_pw_root "${DIL_LINUX_SYSROOT}")
            endif()
            set_source_files_properties("${_a}/dil_audio_linux.cpp" PROPERTIES INCLUDE_DIRECTORIES
                "${_pw_root}/usr/include/pipewire-0.3;${_pw_root}/usr/include/spa-0.2")
        else()
            list(APPEND _s "${_a}/dil_audio_none.cpp" "${_a}/dil_audio_focus_none.cpp")
        endif()
    endif()
    set(${srcs_var} "${_s}" PARENT_SCOPE)
    set(${defs_var} "${_d}" PARENT_SCOPE)
    set(${libs_var} "${_l}" PARENT_SCOPE)
endfunction()

# The .dil files behind the elements, for the controls list and dilc's
# --module flag; empty without AUDIO.
function(dil_audio_controls root files_var args_var)
    set(_f "")
    set(_x "")
    if(DIL_AUDIO)
        file(GLOB _f "${root}/controls/audio/*.dil")
        set(_x --module audio)
    endif()
    set(${files_var} "${_f}" PARENT_SCOPE)
    set(${args_var}  "${_x}" PARENT_SCOPE)
endfunction()
