# dil_app()'s NOTIFICATIONS, BACKGROUND_WORK, DOWNLOADS and PUSH.
#
# The C++ behind them (dil/notify, dil/work, dil/push) is in dil_support like
# everything else and costs an app that never names it nothing. What the flags
# are for is what the linker cannot drop: classes the system instantiates from
# the manifest, the manifest entries themselves, JNI_OnLoad, and Firebase.
#
#   NOTIFICATIONS    DilNotify, the tap trampoline, the alarm/boot receiver;
#                    POST_NOTIFICATIONS, RECEIVE_BOOT_COMPLETED, SCHEDULE_EXACT_ALARM
#   BACKGROUND_WORK  DilWork, DilWorkService (JobScheduler); JNI_OnLoad exported;
#                    RECEIVE_BOOT_COMPLETED
#   DOWNLOADS        DilDownloadReceiver; INTERNET. Implies BACKGROUND_WORK.
#   PUSH             Firebase Messaging (dil/push/dil_fcm.cmake), DilFcm*; needs
#                    PUSH_CONFIG <google-services.json>. Implies the two above.
#                    On the Mac and iOS (D92 stage 4) APNs, and PUSH_CONFIG names the
#                    app's provisioning profile (.provisionprofile / .mobileprovision),
#                    which grants aps-environment: _dil_apple_push_profile().
#
# Each flag also defines DIL_FEATURE_<NAME>=1 on the app (and so on
# dil_support, which inherits the app's definitions): the Windows host reads
# them, and dil::work's download task shows its notification only with
# notifications on.
#
# Manifest entries are written to gen/dil_manifest_additions.txt, one fragment
# file per line; build.ps1 merges them into a copy of the app's manifest before
# linking. Resources of Firebase's AARs go to gen/dil_aar_res.txt, "<package>\t<res dir>".

# PUSH on the Mac and iOS: <profile_out> the absolute path of PUSH_CONFIG's
# provisioning profile, <env_out> its aps-environment ("development" or
# "production"). Both empty without PUSH. A profile without the entitlement, or a
# PUSH_CONFIG that is not a profile, stops the configure: signed with
# aps-environment and no profile granting it, the app would not launch.
function(_dil_apple_push_profile push config profile_out env_out)
    set(${profile_out} "" PARENT_SCOPE)
    set(${env_out} "" PARENT_SCOPE)
    if(NOT push)
        return()
    endif()
    if(NOT config OR NOT config MATCHES "\\.(provisionprofile|mobileprovision)$")
        message(FATAL_ERROR "dil_app(): PUSH on Apple's platforms needs PUSH_CONFIG <the app's provisioning profile> "
                            "(.provisionprofile on the Mac, .mobileprovision on iOS), from the Apple developer account, "
                            "with Push Notifications on for the app's id")
    endif()
    get_filename_component(_p "${config}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    execute_process(COMMAND security cms -D -i "${_p}" OUTPUT_VARIABLE _xml RESULT_VARIABLE _rc ERROR_QUIET)
    string(REGEX MATCH "<key>(com\\.apple\\.developer\\.)?aps-environment</key>[ \t\r\n]*<string>([a-z]+)</string>" _m "${_xml}")
    if(NOT _rc EQUAL 0 OR NOT CMAKE_MATCH_2)
        message(FATAL_ERROR "dil_app(): ${_p} does not grant aps-environment (is Push Notifications on for the app's id, "
                            "and the profile made again since?)")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_p}")
    set(${profile_out} "${_p}" PARENT_SCOPE)
    set(${env_out} "${CMAKE_MATCH_2}" PARENT_SCOPE)
endfunction()

# Sets the implied flags and _dil_feature_defs in the caller (dil_app()'s
# own scope), from its ARG_* variables: a macro for that reason.
macro(_dil_notify_work_flags)
    if(ARG_PUSH)
        set(ARG_NOTIFICATIONS TRUE)
        set(ARG_BACKGROUND_WORK TRUE)
    endif()
    if(ARG_DOWNLOADS)
        set(ARG_BACKGROUND_WORK TRUE)
    endif()
    # ALARMS: the alarm clock rides the notification machinery
    # (the tap queue, the channels, POST_NOTIFICATIONS).
    if(ARG_ALARMS)
        set(ARG_NOTIFICATIONS TRUE)
    endif()
    set(_dil_feature_defs "")
    if(ARG_NOTIFICATIONS)
        list(APPEND _dil_feature_defs DIL_FEATURE_NOTIFICATIONS=1)
    endif()
    if(ARG_BACKGROUND_WORK)
        list(APPEND _dil_feature_defs DIL_FEATURE_WORK=1)
    endif()
    if(ARG_DOWNLOADS)
        list(APPEND _dil_feature_defs DIL_FEATURE_DOWNLOADS=1)
    endif()
    if(ARG_PUSH)
        list(APPEND _dil_feature_defs DIL_FEATURE_PUSH=1)
    endif()
    if(ARG_ALARMS)
        list(APPEND _dil_feature_defs DIL_FEATURE_ALARMS=1)
    endif()
    # KEEP_ALIVE (dil_keepalive.cmake): JNI_OnLoad registers its natives.
    if(DIL_KEEPALIVE)
        list(APPEND _dil_feature_defs DIL_FEATURE_KEEPALIVE=1)
    endif()
    # LINKS / SHARE_IN (dil_inbound.cmake): the hosts call inbound_host_start().
    if(DIL_INBOUND)
        list(APPEND _dil_feature_defs DIL_INBOUND=1)
    endif()
    # ACCESSIBILITY (dil_a11y.cmake): the hosts bridge to the screen reader.
    if(DIL_ACCESSIBILITY)
        list(APPEND _dil_feature_defs DIL_ACCESSIBILITY=1)
    endif()
endmacro()

# _dil_notify_work_android(<java_var> <jars_var>)
#
# Appends the flags' .java files to <java_var> and the jars they compile
# against and dex with (Firebase's) to <jars_var>; writes the manifest and
# resource lists build.ps1 reads, or removes them when no flag is on.
function(_dil_notify_work_android java_var jars_var)
    set(_java "${${java_var}}")
    set(_jars "${${jars_var}}")
    set(_frags "")
    set(_res "")

    if(ARG_NOTIFICATIONS)
        list(APPEND _java "${DIL_ROOT}/notify/android/dil/DilNotify.java"
                          "${DIL_ROOT}/notify/android/dil/DilNotifyTap.java"
                          "${DIL_ROOT}/notify/android/dil/DilNotifyReceiver.java")
        list(APPEND _frags "${DIL_ROOT}/notify/android/manifest.xml")
    endif()
    if(ARG_BACKGROUND_WORK)
        list(APPEND _java "${DIL_ROOT}/work/android/dil/DilWork.java"
                          "${DIL_ROOT}/work/android/dil/DilWorkService.java")
        list(APPEND _frags "${DIL_ROOT}/work/android/manifest.xml")
    endif()
    if(ARG_DOWNLOADS)
        list(APPEND _java "${DIL_ROOT}/work/android/dil/DilDownloadReceiver.java")
        list(APPEND _frags "${DIL_ROOT}/work/android/manifest-downloads.xml")
    endif()
    # ALARMS: DilAlarm, its receiver, the foreground service that
    # rings, and DilActivity (the NativeActivity the app's manifest names).
    if(ARG_ALARMS)
        list(APPEND _java "${DIL_ROOT}/alarm/android/dil/DilAlarm.java"
                          "${DIL_ROOT}/alarm/android/dil/DilAlarmReceiver.java"
                          "${DIL_ROOT}/alarm/android/dil/DilAlarmService.java"
                          "${DIL_ROOT}/alarm/android/dil/DilActivity.java")
        list(APPEND _frags "${DIL_ROOT}/alarm/android/manifest.xml")
    endif()
    # KEEP_ALIVE (dil_keepalive.cmake): the foreground service and its boot receiver.
    if(DIL_KEEPALIVE)
        list(APPEND _java "${DIL_ROOT}/keepalive/android/dil/DilKeepAlive.java"
                          "${DIL_ROOT}/keepalive/android/dil/DilKeepAliveReceiver.java"
                          "${DIL_ROOT}/keepalive/android/dil/DilBackground.java")
        list(APPEND _frags "${DIL_ROOT}/keepalive/android/manifest.xml")
    endif()
    if(ARG_PUSH)
        if(NOT ARG_PUSH_CONFIG)
            message(FATAL_ERROR "dil_app(): PUSH needs PUSH_CONFIG <google-services.json>, "
                                "the file the Firebase console gives for the app")
        endif()
        include("${DIL_ROOT}/push/dil_fcm.cmake")
        dil_fcm_fetch(_fcm_jars _fcm_manifests _fcm_res)

        # The app's package (a variant's, dil_variants.cmake), to pick its
        # client out of the JSON.
        dil_variant_android_package(_pkg)
        get_filename_component(_cfg "${ARG_PUSH_CONFIG}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        set(_cfg_java "${CMAKE_BINARY_DIR}/gen/fcm/DilFcmConfig.java")
        file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/gen/fcm")
        dil_fcm_config("${_cfg}" "${_pkg}" "${_cfg_java}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_cfg}")

        list(APPEND _java "${DIL_ROOT}/push/android/dil/DilFcm.java"
                          "${DIL_ROOT}/push/android/dil/DilFcmService.java"
                          "${DIL_ROOT}/push/android/dil/DilFcmInit.java"
                          "${_cfg_java}")
        list(APPEND _jars ${_fcm_jars})
        list(APPEND _frags "${DIL_ROOT}/push/android/manifest.xml" ${_fcm_manifests})
        list(APPEND _res ${_fcm_res})
    endif()

    # dil_app(... AUDIO record): RECORD_AUDIO (dil/cmake/dil_audio.cmake). The
    # same additions list, so it rides the same merge.
    if(DIL_AUDIO AND "record" IN_LIST DIL_AUDIO_FEATURES)
        list(APPEND _frags "${DIL_ROOT}/audio/android/manifest-record.xml")
    endif()
    # FILE_PROVIDER (asked for, or turned on by Clipboard.setImage / setFiles): the provider's entry, so an
    # app need not declare it itself; one that already does keeps its own.
    if(ARG_FILE_PROVIDER)
        list(APPEND _frags "${DIL_ROOT}/support/android/manifest-fileprovider.xml")
    endif()
    # dil_app(... LINKS / SHARE_IN): the trampoline activity and its filters
    # (dil/cmake/dil_inbound.cmake), generated per app.
    if(DIL_INBOUND)
        list(APPEND _java "${DIL_ROOT}/platform/android/dil/DilInbound.java")
        _dil_inbound_android_manifest(_inbound_frag)
        list(APPEND _frags "${_inbound_frag}")
    endif()

    set(_gen "${CMAKE_BINARY_DIR}/gen")
    if(_frags)
        string(REPLACE ";" "\n" _t "${_frags}")
        file(WRITE "${_gen}/dil_manifest_additions.txt" "${_t}\n")
    else()
        file(REMOVE "${_gen}/dil_manifest_additions.txt")
    endif()
    if(_res)
        string(REPLACE ";" "\n" _t "${_res}")
        file(WRITE "${_gen}/dil_aar_res.txt" "${_t}\n")
    else()
        file(REMOVE "${_gen}/dil_aar_res.txt")
    endif()

    set(${java_var} "${_java}" PARENT_SCOPE)
    set(${jars_var} "${_jars}" PARENT_SCOPE)
endfunction()
