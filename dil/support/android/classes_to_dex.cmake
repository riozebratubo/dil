# Every .class under CLASSES (inner and anonymous classes included), dexed by d8
# into one classes.dex copied to DEX. The APK's own classes.dex: DilFileProvider
# and DilResultActivity, which the system instantiates from the manifest.
#
#   cmake -DCLASSES=<dir> -DD8=<d8> -DJAR=<android.jar> -DWORK=<dir> -DDEX=<file>
#         -P classes_to_dex.cmake
file(GLOB_RECURSE _classes "${CLASSES}/*.class")
if(NOT _classes)
    message(FATAL_ERROR "classes_to_dex: no .class files under ${CLASSES}")
endif()
execute_process(
    COMMAND "${D8}" --release --min-api 24 --lib "${JAR}" --output "${WORK}" ${_classes}
    RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "classes_to_dex: d8 failed (${_rc})")
endif()
file(COPY_FILE "${WORK}/classes.dex" "${DEX}")
