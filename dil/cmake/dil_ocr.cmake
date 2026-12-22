# Opt-in: dil::ocr, text read out of pixels by Tesseract (dil/ocr/dil_ocr.h).
#
#     dil_app(... OCR)          dil::ocr, and the models (tessdata_fast eng + por)
#                               beside the program in tessdata\
#
# Tesseract and Leptonica are fetched and built once, at configure time
# (dil/ocr/fetch_tesseract.cmake), for Windows, Linux, the Mac, Android and iOS
# (D92 stage 4); the models ship with the app: beside the program (Windows,
# Linux), in Resources (the Mac), in the bundle (iOS), in the APK's assets
# (Android, copied out at first use). Anywhere else a stub whose available() is
# false. Without the word, an app that calls
# dil::ocr fails to link with an undefined dil::ocr::Engine: add OCR.
#
# dil_app() strips the word from its arguments and sets DIL_OCR, which
# _dil_define_support() and _dil_app_windows() read.

include("${CMAKE_CURRENT_LIST_DIR}/../ocr/fetch_tesseract.cmake")

# Splits OCR out of the arguments: <rest> gets everything else.
function(dil_ocr_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "OCR")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_OCR  "${_on}"   PARENT_SCOPE)
    set(${rest}  "${_rest}" PARENT_SCOPE)
endfunction()

# The sources, libraries, include directories and definitions, for a build
# that asked; nothing otherwise.
function(dil_ocr_sources root srcs_var libs_var inc_var defs_var)
    set(_s "")
    set(_l "")
    set(_i "")
    set(_d "")
    if(DIL_OCR)
        if((WIN32 AND NOT ANDROID) OR ANDROID OR DIL_PLATFORM MATCHES "^(linux|macos|ios)$")
            dil_fetch_tesseract(_prefix _libs)
            dil_fetch_tessdata(_tessdata _models)
            list(APPEND _s "${root}/ocr/dil_ocr_tesseract.cpp")
            list(APPEND _l ${_libs})
            list(APPEND _i "${_prefix}/include")
            # A build run from its build directory finds the fetched models.
            list(APPEND _d "DIL_OCR_FETCHED_TESSDATA=\"${_tessdata}\"")
        else()
            list(APPEND _s "${root}/ocr/dil_ocr_none.cpp")
        endif()
    endif()
    set(${srcs_var} "${_s}" PARENT_SCOPE)
    set(${libs_var} "${_l}" PARENT_SCOPE)
    set(${inc_var}  "${_i}" PARENT_SCOPE)
    set(${defs_var} "${_d}" PARENT_SCOPE)
endfunction()

# The models' files (none without OCR): what a host ships its own way.
function(dil_ocr_models files_var)
    set(_models "")
    if(DIL_OCR)
        dil_fetch_tessdata(_tessdata _models)
    endif()
    set(${files_var} "${_models}" PARENT_SCOPE)
endfunction()

# The models beside the exe, as dil_shared_libs.txt lines
# ("tessdata/eng.traineddata<TAB>file"), for a Windows build that asked.
function(dil_ocr_beside lines_var)
    set(_lines "")
    if(DIL_OCR)
        dil_fetch_tessdata(_tessdata _models)
        foreach(_m IN LISTS _models)
            get_filename_component(_n "${_m}" NAME)
            list(APPEND _lines "tessdata/${_n}\t${_m}")
        endforeach()
    endif()
    set(${lines_var} "${_lines}" PARENT_SCOPE)
endfunction()
