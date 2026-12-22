# Opt-in: dil::media, the device's photo and video library (dil/media/dil_media.h).
#
#     dil_app(... MEDIA_LIBRARY)   MediaStore on Android (DilMedia.java, a dex of its
#                                  own embedded in libmain.so); a folder of pictures
#                                  on a desktop and in the preview
#
# Without the word, an app that calls dil::media fails to link with an undefined
# dil::media::albums (or whichever it named first): add MEDIA_LIBRARY. The
# permissions are the app's own manifest's business -- see dil_media.h.
#
# dil_app() strips the word from its arguments and sets DIL_MEDIA, which
# _dil_define_support() and the preview's nested project read.

# Splits MEDIA_LIBRARY out of the arguments: <rest> gets everything else.
function(dil_media_split_args rest)
    set(_rest "")
    set(_on FALSE)
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "MEDIA_LIBRARY")
            set(_on TRUE)
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(DIL_MEDIA "${_on}"   PARENT_SCOPE)
    set(${rest}   "${_rest}" PARENT_SCOPE)
endfunction()

# The sources and libraries, for a build that asked; nothing otherwise. On
# Android the Java is compiled and embedded here (javac, d8, dex_to_cpp.cmake),
# or a stub stands in when the build has no JDK.
function(dil_media_sources root srcs_var libs_var)
    set(_s "")
    set(_l "")
    if(DIL_MEDIA)
        list(APPEND _s "${root}/media/dil_media.cpp")
        if(ANDROID)
            list(APPEND _s "${root}/media/dil_media_android.cpp")
            list(APPEND _l jnigraphics)
            if(DIL_JAVAC AND DIL_D8 AND DIL_ANDROID_JAR)
                set(_java "${root}/media/android/DilMedia.java")
                set(_work "${CMAKE_BINARY_DIR}/dil_media")
                set(_cpp  "${_work}/dil_media_dex.cpp")
                add_custom_command(
                    OUTPUT  "${_cpp}"
                    COMMAND "${CMAKE_COMMAND}" -E remove_directory "${_work}/classes"
                    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_work}/classes"
                    COMMAND "${DIL_JAVAC}" -source 8 -target 8 -Xlint:-options -nowarn
                            -bootclasspath "${DIL_ANDROID_JAR}" -d "${_work}/classes" "${_java}"
                    COMMAND "${CMAKE_COMMAND}" "-DCLASSES=${_work}/classes" "-DD8=${DIL_D8}"
                            "-DJAR=${DIL_ANDROID_JAR}" "-DOUT=${_work}" "-DCPP=${_cpp}"
                            "-DNS=media" "-DSYMBOL=kMediaDex"
                            -P "${root}/support/android/dex_to_cpp.cmake"
                    DEPENDS "${_java}" "${root}/support/android/dex_to_cpp.cmake"
                    COMMENT "DIL: dil::media's Java, javac and d8 into libmain.so"
                    VERBATIM)
                list(APPEND _s "${_cpp}")
            else()
                list(APPEND _s "${root}/media/dil_media_dex_none.cpp")
            endif()
        elseif(NOT (APPLE AND DIL_PLATFORM STREQUAL "ios"))
            list(APPEND _s "${root}/media/dil_media_desktop.cpp")
        endif()
    endif()
    set(${srcs_var} "${_s}" PARENT_SCOPE)
    set(${libs_var} "${_l}" PARENT_SCOPE)
endfunction()
