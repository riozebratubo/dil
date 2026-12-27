# dil_app() for the Mac.
#
# Included by dil/CMakeLists.txt. Builds <App>.app from the same arguments dil_android_app() takes: the
# executable (universal: arm64 + x86_64), the app's identity from MacManifest.json (a generated header and the
# Info.plist), the icon (dilc --png-to-icns), the asset pack in Contents/Resources and libpdfium.dylib in
# Contents/Frameworks. `build.sh --platform macos` (tools/macos/build-macos.sh) then signs and zips it.
#
# Only meaningful with DIL_PLATFORM=macos (the toolchain file dil/cmake/macos-clang.cmake sets it).

if(NOT DIL_PLATFORM STREQUAL "macos")
    return()
endif()

# The Mac code is Objective-C++ (.mm), with ARC; enabled here, at file scope, for every app.
enable_language(OBJCXX)

# What every Mac target is built with: the size flags clang takes for Mach-O (no ELF section naming), and ld64's
# dead stripping. DIL_SIZE_FLAGS came from dil/CMakeLists.txt.
set(DIL_SIZE_FLAGS
    -Oz -flto=full -fno-exceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables
    -fstack-protector-strong -fno-threadsafe-statics -fomit-frame-pointer -fmerge-all-constants
    -fvisibility=hidden -fvisibility-inlines-hidden)
set(DIL_SIZE_FLAGS_C -Oz -flto=full -fstack-protector-strong -fomit-frame-pointer -fvisibility=hidden)
set(DIL_LINK_FLAGS -Wl,-dead_strip -Wl,-dead_strip_dylibs)

# Definitions every Mac target gets, and what dil_support inherits from it.
# DIL_GPU_DISPATCH + DIL_HAVE_METAL: Metal and OpenGL in one binary, picked at start (--renderer).
set(DIL_MACOS_DEFINITIONS DIL_MACOS=1 DIL_MACOS_DESKTOP=1 DIL_GPU_DISPATCH DIL_HAVE_METAL)

# The frameworks the Mac layer speaks to. Linked weakly where a framework is newer than macOS 12 would need --
# none is today.
set(DIL_MACOS_FRAMEWORKS
    "-framework Cocoa" "-framework QuartzCore" "-framework Metal" "-framework CoreVideo" "-framework IOKit"
    "-framework Carbon" "-framework Security" "-framework CoreText" "-framework CoreGraphics"
    "-framework Network" "-framework AVFoundation" "-framework CoreMedia" "-framework CoreBluetooth"
    "-framework UniformTypeIdentifiers" "-framework UserNotifications")

# C string literal contents: backslashes and quotes escaped (dil_windows.cmake has the same; it is inert here).
if(NOT COMMAND _dil_c_escape)
    function(_dil_c_escape out text)
        string(REPLACE "\\" "\\\\" _t "${text}")
        string(REPLACE "\"" "\\\"" _t "${_t}")
        set(${out} "${_t}" PARENT_SCOPE)
    endfunction()
endif()

# XML text: &, < and > escaped, for the Info.plist.
function(_dil_xml_escape out text)
    string(REPLACE "&" "&amp;" _t "${text}")
    string(REPLACE "<" "&lt;" _t "${_t}")
    string(REPLACE ">" "&gt;" _t "${_t}")
    set(${out} "${_t}" PARENT_SCOPE)
endfunction()

function(_dil_macos_json out json path default)
    string(JSON _v ERROR_VARIABLE _err GET "${json}" ${path})
    if(_err OR _v STREQUAL "")
        set(${out} "${default}" PARENT_SCOPE)
    else()
        set(${out} "${_v}" PARENT_SCOPE)
    endif()
endfunction()

# Reads and checks MacManifest[.<variant>].json and sets the DILMAC_* variables in the caller's scope.
# docs: dil/README.md, "The MacManifest.json reference".
function(_dil_read_macos_manifest)
    # A variant with no MacManifest.<variant>.json of its own takes the plain one,
    # its identity suffixed (dil_variants.cmake).
    # Manifest.json with MacManifest[.<variant>].json's keys over it (dil_manifest.cmake). single_instance
    # is accepted and means nothing here: a Mac app is one instance anyway.
    dil_manifest_merge(_json _found _leaf _variant_suffix "MacManifest"
        name id bundle_id description icon category copyright min_size default_size file_associations
        usage titlebar allow_http single_instance agent)
    get_filename_component(_dir_name "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    string(TOLOWER "${_dir_name}" _dir_id)
    string(REGEX REPLACE "[^a-z0-9]+" "" _dir_id "${_dir_id}")
    if(NOT _found)
        message(FATAL_ERROR "DIL: no Manifest.json or ${_leaf} in ${CMAKE_CURRENT_SOURCE_DIR}: build.sh --platform macos "
                            "requires one (tools/linux/make-manifests.py --mac writes it from the LinuxManifest.json)")
    endif()

    _dil_macos_json(_name "${_json}" name "${PROJECT_NAME}")
    _dil_macos_json(_id "${_json}" id "org.dil.${_dir_id}")
    _dil_macos_json(_bundle "${_json}" bundle_id "${_id}")
    if(_variant_suffix)
        dil_variant_label(_vl)
        set(_name "${_name} (${DIL_APP_VARIANT})")
        set(_id "${_id}.${_vl}")
        set(_bundle "${_bundle}.${_vl}")
    endif()
    # CFBundleIdentifier: letters, digits, hyphens and dots only, reverse-DNS.
    if(NOT _bundle MATCHES "^[A-Za-z0-9-]+(\\.[A-Za-z0-9-]+)+$")
        message(FATAL_ERROR "${_leaf}: bundle_id \"${_bundle}\" must be reverse-DNS of letters, digits and hyphens "
                            "(org.example.App): it is the CFBundleIdentifier, the Keychain service and the data folder")
    endif()
    _dil_macos_json(_description "${_json}" description "${_name}")
    _dil_macos_json(_icon "${_json}" icon "")
    _dil_macos_json(_category "${_json}" category "public.app-category.utilities")
    if(NOT _category MATCHES "^public\\.app-category\\.[a-z-]+$")
        message(FATAL_ERROR "${_leaf}: category \"${_category}\" is an LSApplicationCategoryType "
                            "(public.app-category.productivity, ...)")
    endif()
    _dil_macos_json(_copyright "${_json}" copyright "")
    _dil_macos_json(_titlebar "${_json}" titlebar "standard")
    if(NOT _titlebar MATCHES "^(standard|transparent)$")
        message(FATAL_ERROR "${_leaf}: titlebar is \"standard\" or \"transparent\"")
    endif()
    set(_http FALSE)
    string(JSON _h ERROR_VARIABLE _err GET "${_json}" allow_http)
    if(NOT _err AND (_h STREQUAL "ON" OR _h STREQUAL "true" OR _h STREQUAL "TRUE"))
        set(_http TRUE)
    endif()
    # An agent: no Dock icon and no menu bar of its own (LSUIElement) -- a bar, a menu-bar utility.
    set(_agent FALSE)
    string(JSON _a ERROR_VARIABLE _err GET "${_json}" agent)
    if(NOT _err AND (_a STREQUAL "ON" OR _a STREQUAL "true" OR _a STREQUAL "TRUE"))
        set(_agent TRUE)
    endif()

    set(_min_w 320)
    set(_min_h 400)
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" min_size)
    if(NOT _err)
        if(NOT _n EQUAL 2)
            message(FATAL_ERROR "${_leaf}: min_size is [width, height] in points")
        endif()
        string(JSON _min_w GET "${_json}" min_size 0)
        string(JSON _min_h GET "${_json}" min_size 1)
    endif()
    set(_def_w 1024)
    set(_def_h 720)
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" default_size)
    if(NOT _err)
        if(NOT _n EQUAL 2)
            message(FATAL_ERROR "${_leaf}: default_size is [width, height] in points")
        endif()
        string(JSON _def_w GET "${_json}" default_size 0)
        string(JSON _def_h GET "${_json}" default_size 1)
    endif()
    foreach(_v _min_w _min_h _def_w _def_h)
        if(NOT ${_v} MATCHES "^[0-9]+$" OR ${_v} LESS 100)
            message(FATAL_ERROR "${_leaf}: sizes are whole numbers of points, 100 or more")
        endif()
    endforeach()
    if(_def_w LESS _min_w OR _def_h LESS _min_h)
        message(FATAL_ERROR "${_leaf}: default_size is smaller than min_size")
    endif()

    # The usage strings TCC shows (and without which the app is killed on first use): camera, microphone,
    # bluetooth.
    set(_usage "")
    string(JSON _ut ERROR_VARIABLE _err TYPE "${_json}" usage)
    if(NOT _err)
        if(NOT _ut STREQUAL "OBJECT")
            message(FATAL_ERROR "${_leaf}: usage is { \"camera\": \"why\", \"microphone\": ..., \"bluetooth\": ..., \"apple_events\": ... }")
        endif()
        string(JSON _un LENGTH "${_json}" usage)
        if(_un GREATER 0)
            math(EXPR _ulast "${_un} - 1")
            foreach(_i RANGE ${_ulast})
                string(JSON _k MEMBER "${_json}" usage ${_i})
                if(NOT _k MATCHES "^(camera|microphone|bluetooth|apple_events)$")
                    message(FATAL_ERROR "${_leaf}: usage.${_k}: the usages are camera, microphone, bluetooth and apple_events")
                endif()
                string(JSON _txt GET "${_json}" usage ${_k})
                if(_txt STREQUAL "")
                    message(FATAL_ERROR "${_leaf}: usage.${_k} needs the sentence the permission prompt shows")
                endif()
                list(APPEND _usage "${_k}=${_txt}")
            endforeach()
        endif()
    endif()

    # Document types: { "extension": ".epub", "name": "EPUB book", "mime": "application/epub+zip",
    #                   "uti": "org.idpf.epub-container", "role": "Viewer" }.
    set(_assoc "")
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" file_associations)
    if(NOT _err AND _n GREATER 0)
        math(EXPR _last "${_n} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _ext ERROR_VARIABLE _e1 GET "${_json}" file_associations ${_i} extension)
            string(JSON _aname ERROR_VARIABLE _e2 GET "${_json}" file_associations ${_i} name)
            string(JSON _mime ERROR_VARIABLE _e3 GET "${_json}" file_associations ${_i} mime)
            string(JSON _uti ERROR_VARIABLE _e4 GET "${_json}" file_associations ${_i} uti)
            string(JSON _role ERROR_VARIABLE _e5 GET "${_json}" file_associations ${_i} role)
            if(_e1 OR NOT _ext MATCHES "^\\.[A-Za-z0-9]+$")
                message(FATAL_ERROR "${_leaf}: file_associations[${_i}] needs an \"extension\" like \".epub\"")
            endif()
            if(_e2)
                set(_aname "${_ext} file")
            endif()
            if(_e3)
                set(_mime "")
            endif()
            if(_e4)
                set(_uti "")
            endif()
            if(_e5)
                set(_role "Viewer")
            endif()
            if(NOT _role MATCHES "^(Viewer|Editor|None)$")
                message(FATAL_ERROR "${_leaf}: file_associations[${_i}].role is Viewer, Editor or None")
            endif()
            list(APPEND _assoc "${_ext}|${_aname}|${_mime}|${_uti}|${_role}")
        endforeach()
    endif()

    set(DILMAC_JSON        "${_json}"        PARENT_SCOPE)
    set(DILMAC_LEAF        "${_leaf}"        PARENT_SCOPE)
    set(DILMAC_NAME        "${_name}"        PARENT_SCOPE)
    set(DILMAC_ID          "${_bundle}"      PARENT_SCOPE)
    set(DILMAC_DESCRIPTION "${_description}" PARENT_SCOPE)
    set(DILMAC_ICON        "${_icon}"        PARENT_SCOPE)
    set(DILMAC_CATEGORY    "${_category}"    PARENT_SCOPE)
    set(DILMAC_COPYRIGHT   "${_copyright}"   PARENT_SCOPE)
    set(DILMAC_TITLEBAR    "${_titlebar}"    PARENT_SCOPE)
    set(DILMAC_HTTP        "${_http}"        PARENT_SCOPE)
    set(DILMAC_AGENT       "${_agent}"       PARENT_SCOPE)
    set(DILMAC_USAGE       "${_usage}"       PARENT_SCOPE)
    set(DILMAC_ASSOC       "${_assoc}"       PARENT_SCOPE)
    set(DILMAC_MIN_W       "${_min_w}"       PARENT_SCOPE)
    set(DILMAC_MIN_H       "${_min_h}"       PARENT_SCOPE)
    set(DILMAC_DEF_W       "${_def_w}"       PARENT_SCOPE)
    set(DILMAC_DEF_H       "${_def_h}"       PARENT_SCOPE)
endfunction()

# The Info.plist, from the manifest and the version.
function(_dil_macos_plist out exe version version_code)
    _dil_xml_escape(_name "${DILMAC_NAME}")
    _dil_xml_escape(_desc "${DILMAC_DESCRIPTION}")
    _dil_xml_escape(_copy "${DILMAC_COPYRIGHT}")
    set(_p "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n")
    string(APPEND _p "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n")
    string(APPEND _p "<plist version=\"1.0\">\n<dict>\n")
    macro(_kv k v)
        string(APPEND _p "\t<key>${k}</key>\n\t<string>${v}</string>\n")
    endmacro()
    _kv(CFBundleDevelopmentRegion "en")
    _kv(CFBundleExecutable "${exe}")
    _kv(CFBundleIdentifier "${DILMAC_ID}")
    _kv(CFBundleInfoDictionaryVersion "6.0")
    _kv(CFBundleName "${_name}")
    _kv(CFBundleDisplayName "${_name}")
    _kv(CFBundlePackageType "APPL")
    _kv(CFBundleShortVersionString "${version}")
    _kv(CFBundleVersion "${version_code}")
    _kv(CFBundleIconFile "AppIcon")
    _kv(LSApplicationCategoryType "${DILMAC_CATEGORY}")
    _kv(LSMinimumSystemVersion "12.0")
    _kv(NSHumanReadableCopyright "${_copy}")
    _kv(NSPrincipalClass "NSApplication")
    _kv(CFBundleGetInfoString "${_desc}")
    string(APPEND _p "\t<key>NSHighResolutionCapable</key>\n\t<true/>\n")
    string(APPEND _p "\t<key>NSSupportsAutomaticGraphicsSwitching</key>\n\t<true/>\n")
    foreach(_u IN LISTS DILMAC_USAGE)
        string(REGEX MATCH "^([a-z_]+)=(.*)$" _m "${_u}")
        _dil_xml_escape(_txt "${CMAKE_MATCH_2}")
        if(CMAKE_MATCH_1 STREQUAL "camera")
            _kv(NSCameraUsageDescription "${_txt}")
        elseif(CMAKE_MATCH_1 STREQUAL "microphone")
            _kv(NSMicrophoneUsageDescription "${_txt}")
        elseif(CMAKE_MATCH_1 STREQUAL "bluetooth")
            _kv(NSBluetoothAlwaysUsageDescription "${_txt}")
        elseif(CMAKE_MATCH_1 STREQUAL "apple_events")
            _kv(NSAppleEventsUsageDescription "${_txt}")
        endif()
    endforeach()
    if(DILMAC_AGENT)
        string(APPEND _p "\t<key>LSUIElement</key>\n\t<true/>\n")
    endif()
    # Cleartext HTTP: App Transport Security only matters to NSURLSession, but an app that says it talks plain
    # HTTP says so here too (decision 12), whichever backend ships.
    if(DILMAC_HTTP)
        string(APPEND _p "\t<key>NSAppTransportSecurity</key>\n\t<dict>\n\t\t<key>NSAllowsArbitraryLoads</key>\n\t\t<true/>\n\t</dict>\n")
    endif()
    if(DILMAC_ASSOC)
        string(APPEND _p "\t<key>CFBundleDocumentTypes</key>\n\t<array>\n")
        set(_exports "")
        foreach(_a IN LISTS DILMAC_ASSOC)
            string(REPLACE "|" ";" _f "${_a}")
            list(GET _f 0 _ext)
            list(GET _f 1 _aname)
            list(GET _f 2 _mime)
            list(GET _f 3 _uti)
            list(GET _f 4 _role)
            string(SUBSTRING "${_ext}" 1 -1 _bare)
            _dil_xml_escape(_aname "${_aname}")
            string(APPEND _p "\t\t<dict>\n\t\t\t<key>CFBundleTypeName</key>\n\t\t\t<string>${_aname}</string>\n")
            string(APPEND _p "\t\t\t<key>CFBundleTypeRole</key>\n\t\t\t<string>${_role}</string>\n")
            string(APPEND _p "\t\t\t<key>LSHandlerRank</key>\n\t\t\t<string>Alternate</string>\n")
            string(APPEND _p "\t\t\t<key>CFBundleTypeExtensions</key>\n\t\t\t<array><string>${_bare}</string></array>\n")
            if(_mime)
                string(APPEND _p "\t\t\t<key>CFBundleTypeMIMETypes</key>\n\t\t\t<array><string>${_mime}</string></array>\n")
            endif()
            if(_uti)
                string(APPEND _p "\t\t\t<key>LSItemContentTypes</key>\n\t\t\t<array><string>${_uti}</string></array>\n")
                # The type itself, imported: Finder then knows it even with no other app declaring it.
                string(APPEND _exports "\t\t<dict>\n\t\t\t<key>UTTypeIdentifier</key>\n\t\t\t<string>${_uti}</string>\n")
                string(APPEND _exports "\t\t\t<key>UTTypeDescription</key>\n\t\t\t<string>${_aname}</string>\n")
                string(APPEND _exports "\t\t\t<key>UTTypeConformsTo</key>\n\t\t\t<array><string>public.data</string></array>\n")
                string(APPEND _exports "\t\t\t<key>UTTypeTagSpecification</key>\n\t\t\t<dict>\n")
                string(APPEND _exports "\t\t\t\t<key>public.filename-extension</key>\n\t\t\t\t<array><string>${_bare}</string></array>\n")
                if(_mime)
                    string(APPEND _exports "\t\t\t\t<key>public.mime-type</key>\n\t\t\t\t<array><string>${_mime}</string></array>\n")
                endif()
                string(APPEND _exports "\t\t\t</dict>\n\t\t</dict>\n")
            endif()
            string(APPEND _p "\t\t</dict>\n")
        endforeach()
        string(APPEND _p "\t</array>\n")
        if(_exports)
            string(APPEND _p "\t<key>UTImportedTypeDeclarations</key>\n\t<array>\n${_exports}\t</array>\n")
        endif()
    endif()
    # dil_app(... LINKS): the schemes `open myapp:...` reaches the app by (dil_inbound.cmake).
    dil_inbound_apple_url_types(_url_types "${DILMAC_ID}" FALSE)
    string(APPEND _p "${_url_types}")
    string(APPEND _p "</dict>\n</plist>\n")
    set(${out} "${_p}" PARENT_SCOPE)
endfunction()

# The entitlements a signed build's hardened runtime is given: only what the manifest's usages ask for (Q12).
function(_dil_macos_entitlements out)
    set(_e "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n")
    string(APPEND _e "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n")
    string(APPEND _e "<plist version=\"1.0\">\n<dict>\n")
    foreach(_u IN LISTS DILMAC_USAGE)
        string(REGEX MATCH "^([a-z_]+)=" _m "${_u}")   # a usage's name may hold an underscore (apple_events)
        if(CMAKE_MATCH_1 STREQUAL "camera")
            string(APPEND _e "\t<key>com.apple.security.device.camera</key>\n\t<true/>\n")
        elseif(CMAKE_MATCH_1 STREQUAL "microphone")
            string(APPEND _e "\t<key>com.apple.security.device.audio-input</key>\n\t<true/>\n")
        elseif(CMAKE_MATCH_1 STREQUAL "bluetooth")
            string(APPEND _e "\t<key>com.apple.security.device.bluetooth</key>\n\t<true/>\n")
        elseif(CMAKE_MATCH_1 STREQUAL "apple_events")
            # Without it the hardened runtime refuses every Apple Event the app sends.
            string(APPEND _e "\t<key>com.apple.security.automation.apple-events</key>\n\t<true/>\n")
        endif()
    endforeach()
    # PUSH: what the embedded profile grants (D92 stage 4).
    if(DILMAC_APS_ENV)
        string(APPEND _e "\t<key>com.apple.developer.aps-environment</key>\n\t<string>${DILMAC_APS_ENV}</string>\n")
    endif()
    string(APPEND _e "</dict>\n</plist>\n")
    set(${out} "${_e}" PARENT_SCOPE)
endfunction()

function(_dil_app_macos)
    cmake_parse_arguments(ARG "SQL;PDFIUM;FILE_PROVIDER;RESULT_ACTIVITY;REGEX;REGEX_UNICODE;NOTIFICATIONS;BACKGROUND_WORK;DOWNLOADS;PUSH;ALARMS"
        "NAMESPACE;STYLE;MAX_LAYOUT_PASSES;REQUEST_NAMESPACE;QUERY_NAMESPACE;COLORS;FONT_SIZES;VERSION_NAME;VERSION_CODE;PUSH_CONFIG;SQLITE"
        "SOURCES;DIL;REQUESTS;QUERIES;ROUTES;ASSETS;ICONS;FONTS;INCLUDES;PREVIEW_HARNESS;SHARED_LIBS;EXTERNAL_SUBDIRS;LIBS;DEFINES"
        ${ARGN})

    if(ARG_QUERIES)
        set(ARG_SQL TRUE)
    endif()
    _dil_notify_work_flags()
    # PUSH: APNs, its profile and environment (D92 stage 4).
    _dil_apple_push_profile("${ARG_PUSH}" "${ARG_PUSH_CONFIG}" DILMAC_PUSH_PROFILE DILMAC_APS_ENV)
    if(NOT ARG_DIL)
        message(FATAL_ERROR "dil_app(): DIL <file.dil>... is required, and the first one is the app's screen.")
    endif()
    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "ui")
    endif()

    _dil_read_macos_manifest()
    # The version: VERSION_NAME / VERSION_CODE, else the merged manifest's
    # (Manifest.json, or this platform's own), else project(VERSION), else 0.0.0.
    dil_manifest_version(ARG_VERSION_NAME ARG_VERSION_CODE "${DILMAC_JSON}")

    set(_gen "${CMAKE_BINARY_DIR}/gen")
    file(MAKE_DIRECTORY "${_gen}")
    set(_target main)
    # The executable inside Contents/MacOS: the app's name with nothing a shell would trip on.
    string(REGEX REPLACE "[^A-Za-z0-9_.-]" "" _exe "${DILMAC_NAME}")
    if(_exe STREQUAL "")
        set(_exe "${PROJECT_NAME}")
    endif()

    # --- the identity, as a header the host includes ------------------------
    _dil_c_escape(_c_name "${DILMAC_NAME}")
    _dil_c_escape(_c_id   "${DILMAC_ID}")
    _dil_c_escape(_c_ver  "${ARG_VERSION_NAME}")
    set(_tt 0)
    if(DILMAC_TITLEBAR STREQUAL "transparent")
        set(_tt 1)
    endif()
    set(_h "// Generated by dil_app() from ${DILMAC_LEAF}. Do not edit.\n#pragma once\n\n")
    string(APPEND _h "#define DIL_MACOS_APP_NAME \"${_c_name}\"\n#define DIL_MACOS_APP_ID \"${_c_id}\"\n")
    string(APPEND _h "#define DIL_MACOS_VERSION \"${_c_ver}\"\n#define DIL_MACOS_VERSION_CODE ${ARG_VERSION_CODE}\n")
    string(APPEND _h "#define DIL_MACOS_MIN_W ${DILMAC_MIN_W}\n#define DIL_MACOS_MIN_H ${DILMAC_MIN_H}\n")
    string(APPEND _h "#define DIL_MACOS_DEFAULT_W ${DILMAC_DEF_W}\n#define DIL_MACOS_DEFAULT_H ${DILMAC_DEF_H}\n")
    string(APPEND _h "#define DIL_MACOS_TITLEBAR_TRANSPARENT ${_tt}\n")
    set(_ag 0)
    if(DILMAC_AGENT)
        set(_ag 1)
    endif()
    string(APPEND _h "#define DIL_MACOS_AGENT ${_ag}\n")
    file(WRITE "${_gen}/dil_macos_app.h.tmp" "${_h}")
    configure_file("${_gen}/dil_macos_app.h.tmp" "${_gen}/dil_macos_app.h" COPYONLY)

    # --- Info.plist and the entitlements ------------------------------------------
    _dil_macos_plist(_plist "${_exe}" "${ARG_VERSION_NAME}" "${ARG_VERSION_CODE}")
    file(WRITE "${_gen}/Info.plist.tmp" "${_plist}")
    configure_file("${_gen}/Info.plist.tmp" "${_gen}/Info.plist" COPYONLY)
    _dil_macos_entitlements(_ent)
    file(WRITE "${_gen}/entitlements.plist.tmp" "${_ent}")
    configure_file("${_gen}/entitlements.plist.tmp" "${_gen}/entitlements.plist" COPYONLY)

    # --- the icon ------------------------------------------------------------------
    # The manifest's icon, else the Android launcher icon the app already has, else DIL's own.
    set(_icon_src "${DIL_ROOT}/linux/default-icon.png")
    if(DILMAC_ICON)
        get_filename_component(_icon_abs "${DILMAC_ICON}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(NOT EXISTS "${_icon_abs}" OR NOT _icon_abs MATCHES "\\.[Pp][Nn][Gg]$")
            message(FATAL_ERROR "${DILMAC_LEAF}: icon ${DILMAC_ICON} must be an existing .png")
        endif()
        set(_icon_src "${_icon_abs}")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
        set(_icon_src "${CMAKE_CURRENT_SOURCE_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
    endif()
    set(_icns "${_gen}/AppIcon.icns")
    add_custom_command(
        OUTPUT  "${_icns}"
        COMMAND "${DILC_EXE}" --png-to-icns "${_icon_src}" "${_icns}"
        DEPENDS "${_icon_src}" "${DILC_EXE}" dilc_host
        COMMENT "the icon for ${DILMAC_ID}"
        VERBATIM)

    # --- the asset pack ------------------------------------------------------------
    set(_pak "${CMAKE_BINARY_DIR}/dil.assets")

    # --- the target ------------------------------------------------------------------
    add_executable(${_target} MACOSX_BUNDLE
        ${ARG_SOURCES}
        "${DIL_ROOT}/app/dil_app_macos.mm"
        "${_icns}"
        "${_pak}")
    set_source_files_properties("${_icns}" "${_pak}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_source_files_properties("${_pak}" PROPERTIES GENERATED TRUE)

    target_include_directories(${_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_gen}")
    if(ARG_INCLUDES)
        target_include_directories(${_target} PRIVATE ${ARG_INCLUDES})
    endif()
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${DIL_SIZE_FLAGS}>)
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:C>:${DIL_SIZE_FLAGS_C}>)
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_compile_definitions(${_target} PRIVATE DIL_UI_NS=${ARG_NAMESPACE} ${DIL_MACOS_DEFINITIONS} ${_dil_feature_defs})
    target_compile_features(${_target} PRIVATE cxx_std_17)
    target_link_options(${_target} PRIVATE ${DIL_LINK_FLAGS} -flto=full)
    target_link_libraries(${_target} PRIVATE ${DIL_MACOS_FRAMEWORKS})
    set_target_properties(${_target} PROPERTIES
        OUTPUT_NAME "${_exe}"
        MACOSX_BUNDLE_INFO_PLIST "${_gen}/Info.plist"
        BUILD_WITH_INSTALL_RPATH TRUE
        INSTALL_RPATH "@executable_path/../Frameworks"
        XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-")
    # The Info.plist is ours, whole: CMake's template would only be filled in.
    set_property(TARGET ${_target} PROPERTY MACOSX_BUNDLE_INFO_PLIST "${_gen}/Info.plist")

    set(_ui_extra "")
    foreach(_k STYLE MAX_LAYOUT_PASSES COLORS FONT_SIZES)
        if(ARG_${_k})
            list(APPEND _ui_extra ${_k} ${ARG_${_k}})
        endif()
    endforeach()
    foreach(_k ASSETS ICONS FONTS)
        if(ARG_${_k})
            list(APPEND _ui_extra ${_k} ${ARG_${_k}})
        endif()
    endforeach()
    # REGEX_UNICODE is REGEX with Unicode's property tables: \p{...} in a pattern
    # made while running.
    if(ARG_REGEX_UNICODE)
        set(ARG_REGEX ON)
    endif()
    if(ARG_REGEX)
        list(APPEND _ui_extra REGEX)
    endif()
    if(ARG_REQUESTS)
        list(APPEND _ui_extra REQUESTS ${ARG_REQUESTS})
        if(ARG_REQUEST_NAMESPACE)
            list(APPEND _ui_extra REQUEST_NAMESPACE ${ARG_REQUEST_NAMESPACE})
        endif()
    endif()
    if(ARG_QUERIES)
        list(APPEND _ui_extra QUERIES ${ARG_QUERIES})
        if(ARG_QUERY_NAMESPACE)
            list(APPEND _ui_extra QUERY_NAMESPACE ${ARG_QUERY_NAMESPACE})
        endif()
    endif()
    # ...and the .nav files: the routes and the Navigator.
    if(ARG_ROUTES)
        list(APPEND _ui_extra ROUTES ${ARG_ROUTES})
    endif()

    dil_add_ui(${_target} ${ARG_DIL} NAMESPACE ${ARG_NAMESPACE} ${_ui_extra})
    target_compile_options(dil_support PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)

    if(ARG_REQUESTS)
        set(_req_ns "req")
        if(ARG_REQUEST_NAMESPACE)
            set(_req_ns "${ARG_REQUEST_NAMESPACE}")
        endif()
        dil_add_requests(${_target} ${ARG_REQUESTS} NAMESPACE ${_req_ns})
    endif()
    if(ARG_SQL)
        dil_add_sql(${_target})
    endif()
    if(ARG_QUERIES)
        set(_qry_ns "qry")
        if(ARG_QUERY_NAMESPACE)
            set(_qry_ns "${ARG_QUERY_NAMESPACE}")
        endif()
        dil_add_queries(${_target} ${ARG_QUERIES} NAMESPACE ${_qry_ns})
    endif()
    if(ARG_REGEX_UNICODE)
        dil_add_regex(${_target} UNICODE)
    elseif(ARG_REGEX)
        dil_add_regex(${_target})
    endif()

    # PDFium: libpdfium.dylib in Contents/Frameworks (rpath @executable_path/../Frameworks), signed with the app.
    set(_frameworks "")
    if(ARG_PDFIUM)
        dil_add_pdfium_macos(${_target} _pdfium_dylib)
        list(APPEND _frameworks "${_pdfium_dylib}")
    endif()
    foreach(_lib IN LISTS ARG_SHARED_LIBS)
        if(_lib MATCHES "\\.dylib$")
            list(APPEND _frameworks "${_lib}")
        endif()
    endforeach()
    # OCR: the models in Resources/tessdata (D92 stage 4).
    dil_ocr_models(_ocr_models)
    foreach(_m IN LISTS _ocr_models)
        target_sources(${_target} PRIVATE "${_m}")
        set_source_files_properties("${_m}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources/tessdata)
    endforeach()
    # VIDEO: FFmpeg's dylibs (dil_video.cmake, D92 stage 4), loaded from Frameworks at run time.
    dil_video_beside(_video_libs)
    list(APPEND _frameworks ${_video_libs})
    # PUSH: the profile, as Contents/embedded.provisionprofile.
    if(DILMAC_PUSH_PROFILE)
        configure_file("${DILMAC_PUSH_PROFILE}" "${_gen}/embedded.provisionprofile" COPYONLY)
        target_sources(${_target} PRIVATE "${_gen}/embedded.provisionprofile")
        set_source_files_properties("${_gen}/embedded.provisionprofile" PROPERTIES MACOSX_PACKAGE_LOCATION ".")
    endif()
    foreach(_lib IN LISTS _frameworks)
        target_sources(${_target} PRIVATE "${_lib}")
        set_source_files_properties("${_lib}" PROPERTIES MACOSX_PACKAGE_LOCATION Frameworks)
    endforeach()

    if(ARG_EXTERNAL_SUBDIRS)
        set(_ext_n 0)
        foreach(_extdir IN LISTS ARG_EXTERNAL_SUBDIRS)
            add_subdirectory("${_extdir}" "${CMAKE_BINARY_DIR}/ext/${_ext_n}")
            math(EXPR _ext_n "${_ext_n}+1")
        endforeach()
    endif()
    if(ARG_LIBS)
        target_link_libraries(${_target} PRIVATE ${ARG_LIBS})
    endif()
    if(ARG_DEFINES)
        target_compile_definitions(${_target} PRIVATE ${ARG_DEFINES})
    endif()

    # The same screens in the desktop preview (dil-preview): not part of this build, asked for
    # with `cmake --build <dir> --target preview` (tools/preview.sh).
    set(_pv_extra "")
    foreach(_k STYLE MAX_LAYOUT_PASSES COLORS FONT_SIZES REQUEST_NAMESPACE QUERY_NAMESPACE)
        if(ARG_${_k})
            list(APPEND _pv_extra ${_k} ${ARG_${_k}})
        endif()
    endforeach()
    list(APPEND _pv_extra INCLUDES ${CMAKE_CURRENT_SOURCE_DIR})
    foreach(_k INCLUDES ICONS FONTS REQUESTS QUERIES ROUTES EXTERNAL_SUBDIRS LIBS DEFINES)
        if(ARG_${_k})
            list(APPEND _pv_extra ${_k} ${ARG_${_k}})
        endif()
    endforeach()
    if(ARG_PREVIEW_HARNESS)
        list(APPEND _pv_extra HARNESS ${ARG_PREVIEW_HARNESS})
    endif()
    foreach(_k SQL REGEX PDFIUM)
        if(ARG_${_k})
            list(APPEND _pv_extra ${_k})
        endif()
    endforeach()
    dil_add_preview(${ARG_DIL} NAMESPACE ${ARG_NAMESPACE} ${_pv_extra})

    set_source_files_properties("${DIL_ROOT}/app/dil_app_macos.mm" PROPERTIES
        OBJECT_DEPENDS "${_gen}/theme.dil.h;${_gen}/dil_macos_app.h")

    # --- the assets, packed after dilc has listed them ---------------------------
    get_target_property(_srcs ${_target} SOURCES)
    set(_gen_deps "")
    foreach(_s IN LISTS _srcs)
        if(_s MATCHES "/gen/[^/]*\\.(dil|req|qry)\\.cpp$")
            list(APPEND _gen_deps "${_s}")
        endif()
    endforeach()
    if(NOT ARG_ASSETS)
        file(WRITE "${_gen}/cmake_assets.dil.assets" "")
    endif()
    # Fonts marked GLYPHS are packed from the cut dilc makes of them (dil_add_ui).
    get_target_property(_font_cuts ${_target} DIL_FONT_SUBSETS)
    if(NOT _font_cuts)
        set(_font_cuts "")
    endif()
    add_custom_command(
        OUTPUT  "${_pak}"
        COMMAND "${DILC_EXE}" --pack-assets "${_gen}" "${_pak}"
        DEPENDS ${_gen_deps} ${_font_cuts} "${_gen}/cmake_assets.dil.assets" "${DILC_EXE}" dilc_host
        COMMENT "packing ${DILMAC_ID}'s assets"
        VERBATIM)
    add_dependencies(${_target} dilc_host)

    set(DIL_MACOS_TARGET "${_target}" CACHE INTERNAL "")
    set(DIL_MACOS_ID "${DILMAC_ID}" CACHE INTERNAL "")
    set(DIL_MACOS_EXE "${_exe}" CACHE INTERNAL "")
    set(DIL_MACOS_APP_NAME "${DILMAC_NAME}" CACHE INTERNAL "")
endfunction()
