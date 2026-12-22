# Opt-in: dil::files, the file toolkit (dil/files/dil_files.h): a parallel
# recursive scan, reading without touching the access time, times and attributes
# captured and restored, the trash and its undo.
#
#     dil_app(... FILE_TOOLS)
#
# Windows and Linux each have a backend; anywhere else a stub says it is not
# there, so an app that names the word still builds. Without the word, a call
# fails to link with an undefined dil::files::...: add FILE_TOOLS.
#
# dil_app() strips the word from its arguments and sets DIL_FILE_TOOLS, which
# _dil_define_support() reads.

# Splits FILE_TOOLS out of the arguments: <rest> gets everything else.
function(dil_files_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "FILE_TOOLS")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_FILE_TOOLS "${_on}"   PARENT_SCOPE)
    set(${rest}        "${_rest}" PARENT_SCOPE)
endfunction()

# The one backend this build takes. Windows links its import libraries by
# #pragma comment in the file.
function(dil_files_sources root out)
    set(_s "")
    if(DIL_FILE_TOOLS)
        if(WIN32 AND NOT ANDROID)
            list(APPEND _s "${root}/files/dil_files_win32.cpp")
        elseif(DIL_PLATFORM STREQUAL "linux")
            list(APPEND _s "${root}/files/dil_files_linux.cpp")
        elseif(DIL_PLATFORM STREQUAL "macos")
            # Linux's POSIX half, the Finder's Trash (D92 stage 4).
            list(APPEND _s "${root}/files/dil_files_linux.cpp" "${root}/files/dil_files_trash_apple.mm")
        else()
            list(APPEND _s "${root}/files/dil_files_none.cpp")
        endif()
    endif()
    set(${out} "${_s}" PARENT_SCOPE)
endfunction()
