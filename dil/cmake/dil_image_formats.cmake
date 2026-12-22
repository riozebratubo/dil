# Opt-in picture formats: none of their code is compiled unless an app asks.
#
#     dil_app(... IMAGE_WEBP)   WebP -- lossy, lossless, alpha, animated: DIL's own
#                               decoder (dil/runtime/dil_webp.cpp)
#     dil_app(... IMAGE_AVIF)   AVIF -- stills, alpha, grids, 8/10/12 bits, sequences:
#                               DIL's own container reader over dav1d
#                               (dil/runtime/dil_avif.cpp, dil/third_party/dav1d)
#     dil_app(... IMAGE_HEIC)   HEIC -- through the platform's decoder: Android 9+
#                               (ImageDecoder), iOS and macOS (ImageIO), Windows with
#                               the HEIF and HEVC Video Extensions (WIC). Linux has
#                               none, and says so.
#
# PNG, JPEG and GIF are always there. Without the word, a file of that kind is
# still recognised, and fails with "needs IMAGE_WEBP in dil_app()" (dilc says
# the same at build time of a packed asset).
#
# dil_app() strips the words from its arguments and sets DIL_IMAGE_WEBP,
# DIL_IMAGE_AVIF and DIL_IMAGE_HEIC, which _dil_define_support(), dilc's
# arguments and the preview's nested project read. dil_add_test() takes the
# same words.

# Splits IMAGE_WEBP, IMAGE_AVIF and IMAGE_HEIC out of the arguments: <rest>
# gets everything else.
function(dil_image_formats_split_args rest)
    set(_rest "")
    set(_webp FALSE)
    set(_avif FALSE)
    set(_heic FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "IMAGE_WEBP")
            set(_webp TRUE)
        elseif(_a STREQUAL "IMAGE_AVIF")
            set(_avif TRUE)
        elseif(_a STREQUAL "IMAGE_HEIC")
            set(_heic TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_IMAGE_WEBP "${_webp}" PARENT_SCOPE)
    set(DIL_IMAGE_AVIF "${_avif}" PARENT_SCOPE)
    set(DIL_IMAGE_HEIC "${_heic}" PARENT_SCOPE)
    set(${rest}        "${_rest}" PARENT_SCOPE)
endfunction()

# What DIL_IMAGE_* ask for, `root` being the dil/ directory, for the platform
# being built:
#   srcs   the decoders' sources, for dil_support / dil_runtime
#   defs   compile definitions for whatever compiles dil_image.cpp
#   libs   libraries to link (dav1d's static library, WIC, ImageIO, ...)
function(dil_image_formats_sources root srcs_var defs_var libs_var)
    set(_s "")
    set(_d "")
    set(_l "")
    if(DIL_IMAGE_WEBP)
        list(APPEND _d DIL_IMAGE_WEBP=1)
        list(APPEND _s "${root}/runtime/dil_webp.cpp")
    endif()
    if(DIL_IMAGE_AVIF)
        list(APPEND _d DIL_IMAGE_AVIF=1)
        list(APPEND _s "${root}/runtime/dil_avif.cpp" "${root}/runtime/dil_heif.cpp")
        dil_dav1d_library("${root}" _dav1d)
        list(APPEND _l ${_dav1d})
    endif()
    if(DIL_IMAGE_HEIC)
        list(APPEND _d DIL_IMAGE_HEIC=1)
        if(NOT "${root}/runtime/dil_heif.cpp" IN_LIST _s)
            list(APPEND _s "${root}/runtime/dil_heif.cpp")
        endif()
        if(ANDROID)
            list(APPEND _s "${root}/runtime/dil_heic_android.cpp")
            list(APPEND _l jnigraphics)
        elseif(WIN32)
            list(APPEND _s "${root}/runtime/dil_heic_win32.cpp")
            list(APPEND _l windowscodecs ole32)
        elseif(APPLE)
            list(APPEND _s "${root}/runtime/dil_heic_apple.mm")
            list(APPEND _l "-framework ImageIO" "-framework CoreGraphics" "-framework CoreFoundation")
        elseif(DIL_PLATFORM STREQUAL "linux")
            # The system's libheif, else its libavcodec under DIL's container reader; both
            # dlopen()ed (D92 stage 4).
            list(APPEND _s "${root}/runtime/dil_heic_linux.cpp")
        else()
            list(APPEND _s "${root}/runtime/dil_heic_none.cpp")
        endif()
    endif()
    set(${srcs_var} "${_s}" PARENT_SCOPE)
    set(${defs_var} "${_d}" PARENT_SCOPE)
    set(${libs_var} "${_l}" PARENT_SCOPE)
endfunction()

# dilc's argument: the formats a packed asset may be in beyond PNG, JPEG and GIF.
function(dil_image_formats_dilc_args out)
    set(_f "")
    if(DIL_IMAGE_WEBP)
        list(APPEND _f webp)
    endif()
    if(DIL_IMAGE_AVIF)
        list(APPEND _f avif)
    endif()
    if(DIL_IMAGE_HEIC)
        list(APPEND _f heic)
    endif()
    if(_f)
        string(REPLACE ";" "," _f "${_f}")
        set(${out} --image-formats "${_f}" PARENT_SCOPE)
    else()
        set(${out} "" PARENT_SCOPE)
    endif()
endfunction()

# dav1d (dil/third_party/dav1d), C only, as the static library dil_dav1d: made
# once per project, the first time an app asks for IMAGE_AVIF. Its bit-depth
# templates are compiled twice, for 8 and for 10/12 bits, as dav1d's own meson
# build compiles them. Always optimised: unoptimised dav1d takes seconds over a
# photo, and nobody steps through it.
function(dil_dav1d_library root target_var)
    set(${target_var} dil_dav1d PARENT_SCOPE)
    if(TARGET dil_dav1d)
        return()
    endif()
    if(NOT CMAKE_C_COMPILER_LOADED)
        message(FATAL_ERROR
            "IMAGE_AVIF builds dav1d, which is C: the project needs C enabled, "
            "project(<name> CXX C) or LANGUAGES CXX C, as DIL's samples have it")
    endif()

    set(_dir "${root}/third_party/dav1d")
    set(_src "${_dir}/src")
    set(_common
        cdf.c cpu.c ctx.c data.c decode.c dequant_tables.c getbits.c intra_edge.c itx_1d.c
        lf_mask.c lib.c log.c mem.c msac.c obu.c pal.c picture.c qm.c ref.c refmvs.c scan.c
        tables.c thread_task.c warpmv.c wedge.c)
    set(_tmpl
        cdef_apply_tmpl.c cdef_tmpl.c fg_apply_tmpl.c filmgrain_tmpl.c ipred_prepare_tmpl.c
        ipred_tmpl.c itx_tmpl.c lf_apply_tmpl.c loopfilter_tmpl.c looprestoration_tmpl.c
        lr_apply_tmpl.c mc_tmpl.c recon_tmpl.c)
    list(TRANSFORM _common PREPEND "${_src}/")
    list(TRANSFORM _tmpl PREPEND "${_src}/")
    if(WIN32)
        list(APPEND _common "${_src}/win32/thread.c")
    endif()

    set(_inc "${_dir}/config" "${_dir}" "${_dir}/include")
    if(MSVC AND NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
        list(APPEND _inc "${_dir}/include/compat/msvc")
        set(_opts /O2 /W0 /wd4028 /wd4090 /wd4996)
    else()
        set(_opts -O2 -w -fvisibility=hidden -fno-math-errno)
        if(NOT CMAKE_C_COMPILER_ID STREQUAL "MSVC")
            list(APPEND _opts -std=gnu11)
        endif()
    endif()
    set(_defs "")
    if(NOT WIN32 AND NOT APPLE)
        list(APPEND _defs _GNU_SOURCE)
    endif()

    foreach(_bits 8 16)
        add_library(dil_dav1d_${_bits} OBJECT ${_tmpl})
        target_include_directories(dil_dav1d_${_bits} PRIVATE ${_inc})
        target_compile_definitions(dil_dav1d_${_bits} PRIVATE BITDEPTH=${_bits} ${_defs})
        target_compile_options(dil_dav1d_${_bits} PRIVATE ${_opts})
        set_target_properties(dil_dav1d_${_bits} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    endforeach()
    add_library(dil_dav1d STATIC ${_common}
        $<TARGET_OBJECTS:dil_dav1d_8> $<TARGET_OBJECTS:dil_dav1d_16>)
    target_include_directories(dil_dav1d PRIVATE ${_inc})
    target_include_directories(dil_dav1d PUBLIC "${_dir}/include")
    target_compile_definitions(dil_dav1d PRIVATE ${_defs})
    target_compile_options(dil_dav1d PRIVATE ${_opts})
    set_target_properties(dil_dav1d PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(NOT WIN32)
        find_package(Threads)
        if(Threads_FOUND)
            target_link_libraries(dil_dav1d PUBLIC Threads::Threads)
        endif()
    endif()
endfunction()
