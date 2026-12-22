# Inbound: links that open the app, and what is shared to it.
#
#     dil_app(... LINKS myapp: https://example.com/app     # schemes and verified links
#                 SHARE_IN text/plain image/*)             # what the share sheet offers it
#
# LINKS     each word is a custom scheme ("myapp:") or a verified https link
#           ("https://example.com" or "https://example.com/app", the path a prefix).
#             Android  a trampoline activity (dil.DilInbound) with VIEW filters;
#                      autoVerify on the https ones (App Links)
#             iOS      CFBundleURLTypes; applinks: in the associated domains
#                      (Universal Links)
#             macOS    CFBundleURLTypes
#             Windows  the scheme under HKCU\Software\Classes, as the file
#                      associations are; https links are not claimable there
#             Linux    x-scheme-handler/<scheme> in the .desktop file
#           Verified links do nothing until the site serves the file the build
#           writes a template of: gen/links/assetlinks.json (Android, at
#           /.well-known/assetlinks.json) and gen/links/apple-app-site-association
#           (iOS). Hosting them is the app's own business.
# SHARE_IN  MIME types the app takes from the share sheet: SEND / SEND_MULTIPLE
#           filters on Android, a share extension on iOS. Text arrives as text,
#           files as readable copies in the app's cache.
#
# Either one links dil::platform's inbound half (dil/platform/dil_inbound*.cpp)
# and the Inbound element (dil/controls/inbound, dilc --module inbound); with
# neither, an app has none of it. dil_app() strips the words from its
# arguments and sets DIL_INBOUND, DIL_LINKS and DIL_SHARE_IN.

# Splits LINKS and SHARE_IN out of the arguments: <rest> gets everything else.
function(dil_inbound_split_args rest)
    set(_rest "")
    set(_mode "")
    set(_links "")
    set(_share "")
    foreach(_a IN LISTS ARGN)
        if(_a STREQUAL "LINKS" OR _a STREQUAL "SHARE_IN")
            set(_mode "${_a}")
        elseif(_a MATCHES "^[A-Z][A-Z_0-9]+$")
            set(_mode "")
            list(APPEND _rest "${_a}")
        elseif(_mode STREQUAL "LINKS")
            if(_a MATCHES "^[A-Za-z][A-Za-z0-9+.-]*:$")
                string(TOLOWER "${_a}" _s)
                if(_s STREQUAL "http:" OR _s STREQUAL "https:" OR _s STREQUAL "file:")
                    message(FATAL_ERROR "dil_app(): LINKS '${_a}' is everyone's scheme; "
                                        "claim a site with https://host/path instead")
                endif()
                list(APPEND _links "${_s}")
            elseif(_a MATCHES "^https://[A-Za-z0-9.*-]+(/[^ ]*)?$")
                list(APPEND _links "${_a}")
            else()
                message(FATAL_ERROR "dil_app(): LINKS takes schemes (\"myapp:\") and https "
                                    "links (\"https://example.com/app\"), not '${_a}'")
            endif()
        elseif(_mode STREQUAL "SHARE_IN")
            if(NOT _a MATCHES "^([a-z]+|\\*)/([A-Za-z0-9.+-]+|\\*)$")
                message(FATAL_ERROR "dil_app(): SHARE_IN takes MIME types (text/plain, "
                                    "image/*, */*), not '${_a}'")
            endif()
            list(APPEND _share "${_a}")
        else()
            list(APPEND _rest "${_a}")
        endif()
    endforeach()
    set(_on FALSE)
    if(_links OR _share)
        set(_on TRUE)
    endif()
    set(DIL_INBOUND  "${_on}"    PARENT_SCOPE)
    set(DIL_LINKS    "${_links}" PARENT_SCOPE)
    set(DIL_SHARE_IN "${_share}" PARENT_SCOPE)
    set(${rest}      "${_rest}"  PARENT_SCOPE)
endfunction()

# The custom schemes of DIL_LINKS, without the colon: "myapp".
function(dil_inbound_schemes out)
    set(_r "")
    foreach(_l IN LISTS DIL_LINKS)
        if(_l MATCHES "^([a-z][a-z0-9+.-]*):$")
            list(APPEND _r "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    set(${out} "${_r}" PARENT_SCOPE)
endfunction()

# The verified links of DIL_LINKS as "host|path" ("example.com|/app", path
# possibly empty).
function(dil_inbound_hosts out)
    set(_r "")
    foreach(_l IN LISTS DIL_LINKS)
        if(_l MATCHES "^https://([^/]+)(/.*)?$")
            set(_p "${CMAKE_MATCH_2}")
            if(_p STREQUAL "/")
                set(_p "")
            endif()
            list(APPEND _r "${CMAKE_MATCH_1}|${_p}")
        endif()
    endforeach()
    set(${out} "${_r}" PARENT_SCOPE)
endfunction()

# What DIL_INBOUND asks for, `root` being the dil/ directory, for the platform
# being built: sources for dil_support and its compile definitions. Writes
# gen/dil_links.cpp, the schemes the host checks a command line against.
function(dil_inbound_sources root srcs_var defs_var)
    set(_s "")
    set(_d "")
    if(DIL_INBOUND)
        set(_p "${root}/platform")
        list(APPEND _d DIL_INBOUND=1)
        list(APPEND _s "${_p}/dil_inbound.cpp" "${_p}/dil_inbound_object.cpp")
        if(ANDROID)
            list(APPEND _s "${_p}/dil_inbound_android.cpp")
        elseif(DIL_PLATFORM STREQUAL "ios")
            list(APPEND _s "${_p}/dil_inbound_ios.mm")
        else()
            list(APPEND _s "${_p}/dil_inbound_host.cpp")
        endif()

        dil_inbound_schemes(_schemes)
        set(_c "// Generated by dil_app() from LINKS. Do not edit.\n")
        string(APPEND _c "#include \"dil/platform/dil_inbound.h\"\n\n")
        string(APPEND _c "namespace dil {\nnamespace platform {\n\n")
        list(LENGTH _schemes _n)
        if(_n GREATER 0)
            string(APPEND _c "static const char* const kSchemes[] = {")
            foreach(_x IN LISTS _schemes)
                string(APPEND _c " \"${_x}\",")
            endforeach()
            string(APPEND _c " };\n\nvoid install_links() { set_link_schemes(kSchemes, ${_n}); }\n")
        else()
            string(APPEND _c "void install_links() {}\n")
        endif()
        string(APPEND _c "\n} // namespace platform\n} // namespace dil\n")
        set(_gen "${CMAKE_BINARY_DIR}/gen")
        file(MAKE_DIRECTORY "${_gen}")
        file(WRITE "${_gen}/dil_links.cpp.tmp" "${_c}")
        configure_file("${_gen}/dil_links.cpp.tmp" "${_gen}/dil_links.cpp" COPYONLY)
        list(APPEND _s "${_gen}/dil_links.cpp")
        _dil_inbound_site_files()
    endif()
    set(${srcs_var} "${_s}" PARENT_SCOPE)
    set(${defs_var} "${_d}" PARENT_SCOPE)
endfunction()

# The element's .dil and dilc's --module flag; empty without LINKS or SHARE_IN.
function(dil_inbound_controls root files_var args_var)
    set(_f "")
    set(_x "")
    if(DIL_INBOUND)
        file(GLOB _f "${root}/controls/inbound/*.dil")
        set(_x --module inbound)
    endif()
    set(${files_var} "${_f}" PARENT_SCOPE)
    set(${args_var}  "${_x}" PARENT_SCOPE)
endfunction()

# XML attribute text.
function(_dil_inbound_xml out text)
    string(REPLACE "&" "&amp;" _t "${text}")
    string(REPLACE "\"" "&quot;" _t "${_t}")
    string(REPLACE "<" "&lt;" _t "${_t}")
    set(${out} "${_t}" PARENT_SCOPE)
endfunction()

# The Android manifest fragment: dil.DilInbound and its filters, written to
# gen/dil_inbound_manifest.xml for build.ps1's merge
# (dil_notify_work.cmake's _dil_notify_work_android() lists it). Returns the
# fragment's path in <out>.
function(_dil_inbound_android_manifest out)
    dil_inbound_schemes(_schemes)
    dil_inbound_hosts(_hosts)
    set(_x "<!-- Generated by dil_app() from LINKS and SHARE_IN. Do not edit. -->\n")
    string(APPEND _x "<dil-manifest-additions xmlns:android=\"http://schemas.android.com/apk/res/android\">\n")
    string(APPEND _x "    <application>\n")
    # Translucent rather than NoDisplay: a share's files are copied before the
    # app comes up, and a NoDisplay activity must finish before it resumes.
    string(APPEND _x "        <activity\n")
    string(APPEND _x "            android:name=\"dil.DilInbound\"\n")
    string(APPEND _x "            android:exported=\"true\"\n")
    string(APPEND _x "            android:theme=\"@android:style/Theme.Translucent.NoTitleBar\"\n")
    # A task of its own: with the app's affinity, the launch it makes would land on its own task
    # ("delivered to top") and the app would never come up.
    string(APPEND _x "            android:taskAffinity=\"\"\n")
    string(APPEND _x "            android:excludeFromRecents=\"true\"\n")
    string(APPEND _x "            android:noHistory=\"true\">\n")
    foreach(_s IN LISTS _schemes)
        string(APPEND _x "            <intent-filter>\n")
        string(APPEND _x "                <action android:name=\"android.intent.action.VIEW\" />\n")
        string(APPEND _x "                <category android:name=\"android.intent.category.DEFAULT\" />\n")
        string(APPEND _x "                <category android:name=\"android.intent.category.BROWSABLE\" />\n")
        string(APPEND _x "                <data android:scheme=\"${_s}\" />\n")
        string(APPEND _x "            </intent-filter>\n")
    endforeach()
    foreach(_h IN LISTS _hosts)
        string(REPLACE "|" ";" _hp "${_h}")
        list(GET _hp 0 _host)
        list(LENGTH _hp _hl)
        set(_path "")
        if(_hl GREATER 1)
            list(GET _hp 1 _path)
        endif()
        _dil_inbound_xml(_path "${_path}")
        string(APPEND _x "            <intent-filter android:autoVerify=\"true\">\n")
        string(APPEND _x "                <action android:name=\"android.intent.action.VIEW\" />\n")
        string(APPEND _x "                <category android:name=\"android.intent.category.DEFAULT\" />\n")
        string(APPEND _x "                <category android:name=\"android.intent.category.BROWSABLE\" />\n")
        string(APPEND _x "                <data android:scheme=\"https\" android:host=\"${_host}\"")
        if(_path)
            string(APPEND _x " android:pathPrefix=\"${_path}\"")
        endif()
        string(APPEND _x " />\n            </intent-filter>\n")
    endforeach()
    if(DIL_SHARE_IN)
        # One filter per action, every type in each: text shares one item, so
        # SEND_MULTIPLE leaves text/* out unless nothing else is named.
        string(APPEND _x "            <intent-filter>\n")
        string(APPEND _x "                <action android:name=\"android.intent.action.SEND\" />\n")
        string(APPEND _x "                <category android:name=\"android.intent.category.DEFAULT\" />\n")
        foreach(_m IN LISTS DIL_SHARE_IN)
            string(APPEND _x "                <data android:mimeType=\"${_m}\" />\n")
        endforeach()
        string(APPEND _x "            </intent-filter>\n")
        set(_multi "")
        foreach(_m IN LISTS DIL_SHARE_IN)
            if(NOT _m MATCHES "^text/")
                list(APPEND _multi "${_m}")
            endif()
        endforeach()
        if(_multi)
            string(APPEND _x "            <intent-filter>\n")
            string(APPEND _x "                <action android:name=\"android.intent.action.SEND_MULTIPLE\" />\n")
            string(APPEND _x "                <category android:name=\"android.intent.category.DEFAULT\" />\n")
            foreach(_m IN LISTS _multi)
                string(APPEND _x "                <data android:mimeType=\"${_m}\" />\n")
            endforeach()
            string(APPEND _x "            </intent-filter>\n")
        endif()
    endif()
    string(APPEND _x "        </activity>\n    </application>\n</dil-manifest-additions>\n")
    set(_f "${CMAKE_BINARY_DIR}/gen/dil_inbound_manifest.xml")
    file(WRITE "${_f}.tmp" "${_x}")
    configure_file("${_f}.tmp" "${_f}" COPYONLY)
    set(${out} "${_f}" PARENT_SCOPE)
endfunction()

# Templates of what a site serves for verified links, in gen/links/: the app's
# own identity filled in where the build knows it. Nothing without https LINKS.
function(_dil_inbound_site_files)
    dil_inbound_hosts(_hosts)
    set(_dir "${CMAKE_BINARY_DIR}/gen/links")
    if(NOT _hosts)
        file(REMOVE_RECURSE "${_dir}")
        return()
    endif()
    file(MAKE_DIRECTORY "${_dir}")

    # Android: the package from the manifest; the certificate's SHA-256 is the
    # signer's (keytool -list -v -keystore <the release keystore>).
    dil_variant_android_package(_pkg)
    if(NOT _pkg)
        set(_pkg "your.package.name")
    endif()
    file(WRITE "${_dir}/assetlinks.json"
"[
  {
    \"relation\": [\"delegate_permission/common.handle_all_urls\"],
    \"target\": {
      \"namespace\": \"android_app\",
      \"package_name\": \"${_pkg}\",
      \"sha256_cert_fingerprints\": [\"<SHA-256 of the signing certificate, AA:BB:...>\"]
    }
  }
]
")

    # iOS: <team id>.<bundle id>, one path pattern per link.
    set(_paths "")
    foreach(_h IN LISTS _hosts)
        string(REPLACE "|" ";" _hp "${_h}")
        list(LENGTH _hp _hl)
        set(_path "")
        if(_hl GREATER 1)
            list(GET _hp 1 _path)
        endif()
        if(_path)
            list(APPEND _paths "\"${_path}\", \"${_path}/*\"")
        else()
            list(APPEND _paths "\"*\"")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _paths)
    list(JOIN _paths ", " _pj)
    file(WRITE "${_dir}/apple-app-site-association"
"{
  \"applinks\": {
    \"apps\": [],
    \"details\": [
      { \"appID\": \"<TEAM ID>.<bundle id>\", \"paths\": [${_pj}] }
    ]
  }
}
")
    file(WRITE "${_dir}/README.txt"
"Verified links (dil_app LINKS https://...) work once each host serves:
  https://<host>/.well-known/assetlinks.json            -- Android App Links
  https://<host>/.well-known/apple-app-site-association -- iOS Universal Links
Fill in the signing certificate's SHA-256 and the Apple team id, then upload.
")
endfunction()

# ---------------------------------------------------------------------------
# Apple: what dil_ios.cmake and dil_macos.cmake put in the bundle
# ---------------------------------------------------------------------------

# The reserved scheme the iOS share extension opens the app with, from the
# bundle id (dil_inbound_ios.mm derives the same).
function(dil_inbound_share_scheme out bundle_id)
    string(TOLOWER "${bundle_id}-dilshare" _s)
    set(${out} "${_s}" PARENT_SCOPE)
endfunction()

# CFBundleURLTypes for the Info.plist (tab-indented as the plist builders
# write): LINKS' schemes, and on iOS with SHARE_IN the share scheme. Empty
# when there are none.
function(dil_inbound_apple_url_types out bundle_id ios)
    dil_inbound_schemes(_schemes)
    if(ios AND DIL_SHARE_IN)
        dil_inbound_share_scheme(_share "${bundle_id}")
        list(APPEND _schemes "${_share}")
    endif()
    set(_p "")
    if(_schemes)
        string(APPEND _p "\t<key>CFBundleURLTypes</key>\n\t<array>\n\t\t<dict>\n")
        string(APPEND _p "\t\t\t<key>CFBundleURLName</key>\n\t\t\t<string>${bundle_id}</string>\n")
        string(APPEND _p "\t\t\t<key>CFBundleURLSchemes</key>\n\t\t\t<array>\n")
        foreach(_s IN LISTS _schemes)
            string(APPEND _p "\t\t\t\t<string>${_s}</string>\n")
        endforeach()
        string(APPEND _p "\t\t\t</array>\n\t\t</dict>\n\t</array>\n")
    endif()
    set(${out} "${_p}" PARENT_SCOPE)
endfunction()

# The iOS entitlements LINKS and SHARE_IN need, as plist entries: the
# associated domains of the https links (Universal Links) and the app group
# the share extension writes into. A device build is signed with what its
# provisioning profile grants (tools/ios/build-ios.sh); these say what the
# profile must grant, and sign the simulator build.
function(dil_inbound_ios_entitlements out bundle_id)
    dil_inbound_hosts(_hosts)
    set(_e "")
    if(_hosts)
        string(APPEND _e "\t<key>com.apple.developer.associated-domains</key>\n\t<array>\n")
        set(_seen "")
        foreach(_h IN LISTS _hosts)
            string(REPLACE "|" ";" _hp "${_h}")
            list(GET _hp 0 _host)
            if(NOT _host IN_LIST _seen)
                list(APPEND _seen "${_host}")
                string(APPEND _e "\t\t<string>applinks:${_host}</string>\n")
            endif()
        endforeach()
        string(APPEND _e "\t</array>\n")
    endif()
    if(DIL_SHARE_IN)
        string(APPEND _e "\t<key>com.apple.security.application-groups</key>\n\t<array>\n")
        string(APPEND _e "\t\t<string>group.${bundle_id}</string>\n\t</array>\n")
    endif()
    set(${out} "${_e}" PARENT_SCOPE)
endfunction()

# The share extension: <app>.app/PlugIns/Share.appex, from
# dil/platform/ios/DilShareExtension.mm and a generated Info.plist whose
# activation rule follows SHARE_IN's types. Built before the app, copied into
# it after; tools/ios/build-ios.sh signs it (--share-profile on a device).
function(dil_inbound_ios_share_extension app_target bundle_id app_name version version_code)
    if(NOT DIL_SHARE_IN)
        return()
    endif()
    set(_dir "${CMAKE_BINARY_DIR}/gen/share")
    file(MAKE_DIRECTORY "${_dir}")
    dil_inbound_share_scheme(_scheme "${bundle_id}")
    _dil_inbound_xml(_name "${app_name}")

    # What the share sheet offers it for.
    set(_text FALSE)
    set(_image FALSE)
    set(_movie FALSE)
    set(_file FALSE)
    foreach(_m IN LISTS DIL_SHARE_IN)
        if(_m STREQUAL "*/*")
            set(_text TRUE)
            set(_image TRUE)
            set(_movie TRUE)
            set(_file TRUE)
        elseif(_m MATCHES "^text/")
            set(_text TRUE)
        elseif(_m MATCHES "^image/")
            set(_image TRUE)
        elseif(_m MATCHES "^video/")
            set(_movie TRUE)
        else()
            set(_file TRUE)
        endif()
    endforeach()
    set(_rule "")
    if(_text)
        string(APPEND _rule "\t\t\t\t<key>NSExtensionActivationSupportsText</key>\n\t\t\t\t<true/>\n")
        string(APPEND _rule "\t\t\t\t<key>NSExtensionActivationSupportsWebURLWithMaxCount</key>\n\t\t\t\t<integer>1</integer>\n")
    endif()
    if(_image)
        string(APPEND _rule "\t\t\t\t<key>NSExtensionActivationSupportsImageWithMaxCount</key>\n\t\t\t\t<integer>20</integer>\n")
    endif()
    if(_movie)
        string(APPEND _rule "\t\t\t\t<key>NSExtensionActivationSupportsMovieWithMaxCount</key>\n\t\t\t\t<integer>20</integer>\n")
    endif()
    if(_file)
        string(APPEND _rule "\t\t\t\t<key>NSExtensionActivationSupportsFileWithMaxCount</key>\n\t\t\t\t<integer>20</integer>\n")
    endif()

    set(_p "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n")
    string(APPEND _p "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n")
    string(APPEND _p "<plist version=\"1.0\">\n<dict>\n")
    foreach(_kv "CFBundleDevelopmentRegion|en" "CFBundleExecutable|Share" "CFBundleIdentifier|${bundle_id}.share"
                "CFBundleInfoDictionaryVersion|6.0" "CFBundleName|Share" "CFBundleDisplayName|${_name}"
                "CFBundlePackageType|XPC!" "CFBundleShortVersionString|${version}" "CFBundleVersion|${version_code}"
                "MinimumOSVersion|16.0" "DilAppGroup|group.${bundle_id}" "DilAppScheme|${_scheme}")
        string(FIND "${_kv}" "|" _bar)
        string(SUBSTRING "${_kv}" 0 ${_bar} _k)
        math(EXPR _bar "${_bar} + 1")
        string(SUBSTRING "${_kv}" ${_bar} -1 _v)
        string(APPEND _p "\t<key>${_k}</key>\n\t<string>${_v}</string>\n")
    endforeach()
    string(APPEND _p "\t<key>NSExtension</key>\n\t<dict>\n")
    string(APPEND _p "\t\t<key>NSExtensionPointIdentifier</key>\n\t\t<string>com.apple.share-services</string>\n")
    string(APPEND _p "\t\t<key>NSExtensionPrincipalClass</key>\n\t\t<string>DilShareViewController</string>\n")
    string(APPEND _p "\t\t<key>NSExtensionAttributes</key>\n\t\t<dict>\n")
    string(APPEND _p "\t\t\t<key>NSExtensionActivationRule</key>\n\t\t\t<dict>\n${_rule}\t\t\t</dict>\n")
    string(APPEND _p "\t\t</dict>\n\t</dict>\n</dict>\n</plist>\n")
    file(WRITE "${_dir}/Info.plist.tmp" "${_p}")
    configure_file("${_dir}/Info.plist.tmp" "${_dir}/Info.plist" COPYONLY)

    # The simulator signs with these; a device with the extension's own profile.
    set(_e "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n")
    string(APPEND _e "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n")
    string(APPEND _e "<plist version=\"1.0\">\n<dict>\n\t<key>get-task-allow</key>\n\t<true/>\n")
    string(APPEND _e "\t<key>com.apple.security.application-groups</key>\n\t<array>\n")
    string(APPEND _e "\t\t<string>group.${bundle_id}</string>\n\t</array>\n</dict>\n</plist>\n")
    file(WRITE "${_dir}/entitlements.plist" "${_e}")

    set(_share ${app_target}_share)
    add_executable(${_share} MACOSX_BUNDLE "${DIL_ROOT}/platform/ios/DilShareExtension.mm")
    set_target_properties(${_share} PROPERTIES
        OUTPUT_NAME "Share"
        BUNDLE_EXTENSION "appex"
        MACOSX_BUNDLE_INFO_PLIST "${_dir}/Info.plist"
        XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO")
    target_compile_options(${_share} PRIVATE -Oz -fobjc-arc -fapplication-extension)
    target_link_options(${_share} PRIVATE -fapplication-extension -e _NSExtensionMain -Wl,-dead_strip)
    target_link_libraries(${_share} PRIVATE "-framework UIKit" "-framework Foundation"
                                            "-framework UniformTypeIdentifiers")
    add_dependencies(${app_target} ${_share})
    add_custom_command(TARGET ${app_target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E rm -rf "$<TARGET_BUNDLE_DIR:${app_target}>/PlugIns/Share.appex"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "$<TARGET_BUNDLE_DIR:${_share}>"
                "$<TARGET_BUNDLE_DIR:${app_target}>/PlugIns/Share.appex"
        COMMENT "the share extension into ${bundle_id}"
        VERBATIM)
endfunction()
