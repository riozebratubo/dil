# The APK's own classes*.dex: every .class under CLASSES
# -- what dil_app()'s flags asked for: the FileProvider, the result activity,
# DilNotify*, DilWork*, DilFcm* -- and every jar in JARS (Firebase's, with
# PUSH), dexed together by d8 into DEXDIR, which then holds classes.dex and,
# past 64K methods, classes2.dex and on. build.ps1 packs whatever is there.
#
#   cmake -DCLASSES=<dir> "-DJARS=<a.jar|b.jar>" -DD8=<d8> -DJAR=<android.jar>
#         -DWORK=<dir> -DDEXDIR=<dir> -P app_dex.cmake
file(GLOB_RECURSE _classes "${CLASSES}/*.class")
if(NOT _classes)
    message(FATAL_ERROR "app_dex: no .class files under ${CLASSES}")
endif()
set(_jars "")
if(JARS)
    string(REPLACE "|" ";" _jars "${JARS}")
endif()

file(REMOVE_RECURSE "${WORK}/dex")
file(MAKE_DIRECTORY "${WORK}/dex")
# Long argument lists (Firebase's jars, hundreds of classes) go through a file.
set(_args "--release\n--min-api\n24\n--lib\n${JAR}\n--output\n${WORK}/dex\n")
foreach(_f IN LISTS _classes _jars)
    string(APPEND _args "${_f}\n")
endforeach()
file(WRITE "${WORK}/d8-args.txt" "${_args}")
execute_process(
    COMMAND "${D8}" "@${WORK}/d8-args.txt"
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE  _err)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "app_dex: d8 failed (${_rc}):\n${_out}${_err}")
endif()

file(REMOVE_RECURSE "${DEXDIR}")
file(MAKE_DIRECTORY "${DEXDIR}")
file(GLOB _dex "${WORK}/dex/classes*.dex")
foreach(_d IN LISTS _dex)
    get_filename_component(_n "${_d}" NAME)
    file(COPY_FILE "${_d}" "${DEXDIR}/${_n}")
endforeach()
list(LENGTH _dex _count)
message(STATUS "DIL: ${_count} dex file(s) for the APK")
