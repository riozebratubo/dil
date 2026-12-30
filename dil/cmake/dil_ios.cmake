# dil_app() for the iPhone and iPad, after dil_macos.cmake.
#
# Included by dil/CMakeLists.txt. Builds <App>.app from the same arguments dil_android_app() takes: the executable
# (a simulator build is x86_64 + arm64, a device build arm64), the app's identity from IosManifest.json (a generated
# header and the Info.plist), the icon (PNGs from sips, named in CFBundleIcons: Q5 -- actool hangs in a virtual
# machine, so the asset catalog is not used), the asset pack at the bundle's root. `build.sh --platform ios`
# (tools/ios/build-ios.sh) then signs it and zips the .ipa.
#
# Only meaningful with DIL_PLATFORM=ios (the toolchain file dil/cmake/ios-clang.cmake sets it).

if(NOT DIL_PLATFORM STREQUAL "ios")
    return()
endif()

# The iOS code is Objective-C++ (.mm), with ARC.
enable_language(OBJCXX)
# dil::alarm's AlarmKit bridge (dil/alarm/dil_alarmkit.swift, D92 stage 4) is Swift: built
# for an app with ALARMS, by the swiftc Xcode brings.
enable_language(Swift)

# What every iOS target is built with: the Mac's size flags (clang for Mach-O) and ld64's dead stripping.
set(DIL_SIZE_FLAGS
    -Oz -flto=full -fno-exceptions -fno-rtti -fno-unwind-tables -fno-asynchronous-unwind-tables
    -fstack-protector-strong -fno-threadsafe-statics -fomit-frame-pointer -fmerge-all-constants
    -fvisibility=hidden -fvisibility-inlines-hidden)
set(DIL_SIZE_FLAGS_C -Oz -flto=full -fstack-protector-strong -fomit-frame-pointer -fvisibility=hidden)
set(DIL_LINK_FLAGS -Wl,-dead_strip -Wl,-dead_strip_dylibs)

# Definitions every iOS target gets, and what dil_support inherits from it. DIL_GPU_DISPATCH + DIL_HAVE_METAL: Metal
# and OpenGL ES in one binary, picked at start (--renderer, DIL_RENDERER).
set(DIL_IOS_DEFINITIONS DIL_IOS=1 DIL_IOS_HOST=1 DIL_GPU_DISPATCH DIL_HAVE_METAL)

set(DIL_IOS_FRAMEWORKS
    "-framework UIKit" "-framework Foundation" "-framework QuartzCore" "-framework Metal" "-framework OpenGLES"
    "-framework CoreGraphics" "-framework CoreText" "-framework Security" "-framework Network"
    "-framework AVFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework CoreBluetooth"
    "-framework UniformTypeIdentifiers" "-framework UserNotifications" "-framework Photos" "-framework PhotosUI"
    "-framework AudioToolbox" "-framework CFNetwork" "-framework BackgroundTasks")

# C string literal contents: backslashes and quotes escaped (dil_windows.cmake and dil_macos.cmake have the same).
if(NOT COMMAND _dil_c_escape)
    function(_dil_c_escape out text)
        string(REPLACE "\\" "\\\\" _t "${text}")
        string(REPLACE "\"" "\\\"" _t "${_t}")
        set(${out} "${_t}" PARENT_SCOPE)
    endfunction()
endif()

if(NOT COMMAND _dil_xml_escape)
    function(_dil_xml_escape out text)
        string(REPLACE "&" "&amp;" _t "${text}")
        string(REPLACE "<" "&lt;" _t "${_t}")
        string(REPLACE ">" "&gt;" _t "${_t}")
        set(${out} "${_t}" PARENT_SCOPE)
    endfunction()
endif()

function(_dil_ios_json out json path default)
    string(JSON _v ERROR_VARIABLE _err GET "${json}" ${path})
    if(_err OR _v STREQUAL "")
        set(${out} "${default}" PARENT_SCOPE)
    else()
        set(${out} "${_v}" PARENT_SCOPE)
    endif()
endfunction()

# The orientations an idiom supports: an array of "portrait", "portrait_upside_down", "landscape_left",
# "landscape_right", or one of the words "all", "portrait", "landscape" (portrait alone is the portrait, not upside
# down). Returns the UIInterfaceOrientation names.
function(_dil_ios_orientations out json key default_list leaf)
    set(_names "")
    string(JSON _t ERROR_VARIABLE _err TYPE "${json}" orientations ${key})
    if(_err)
        set(_in "${default_list}")
    elseif(_t STREQUAL "STRING")
        string(JSON _w GET "${json}" orientations ${key})
        if(_w STREQUAL "all")
            set(_in "portrait;portrait_upside_down;landscape_left;landscape_right")
        elseif(_w STREQUAL "portrait")
            set(_in "portrait")
        elseif(_w STREQUAL "landscape")
            set(_in "landscape_left;landscape_right")
        else()
            message(FATAL_ERROR "${leaf}: orientations.${key} is \"all\", \"portrait\", \"landscape\" or a list")
        endif()
    elseif(_t STREQUAL "ARRAY")
        set(_in "")
        string(JSON _n LENGTH "${json}" orientations ${key})
        if(_n GREATER 0)
            math(EXPR _last "${_n} - 1")
            foreach(_i RANGE ${_last})
                string(JSON _o GET "${json}" orientations ${key} ${_i})
                list(APPEND _in "${_o}")
            endforeach()
        endif()
    else()
        message(FATAL_ERROR "${leaf}: orientations.${key} is a word or a list")
    endif()
    foreach(_o IN LISTS _in)
        if(_o STREQUAL "portrait")
            list(APPEND _names UIInterfaceOrientationPortrait)
        elseif(_o STREQUAL "portrait_upside_down")
            list(APPEND _names UIInterfaceOrientationPortraitUpsideDown)
        elseif(_o STREQUAL "landscape_left")
            list(APPEND _names UIInterfaceOrientationLandscapeLeft)
        elseif(_o STREQUAL "landscape_right")
            list(APPEND _names UIInterfaceOrientationLandscapeRight)
        else()
            message(FATAL_ERROR "${leaf}: orientations.${key}: \"${_o}\" is not an orientation "
                                "(portrait, portrait_upside_down, landscape_left, landscape_right)")
        endif()
    endforeach()
    if(NOT _names)
        message(FATAL_ERROR "${leaf}: orientations.${key} is empty")
    endif()
    set(${out} "${_names}" PARENT_SCOPE)
endfunction()

# Reads and checks IosManifest[.<variant>].json and sets the DILIOS_* variables in the caller's scope.
# docs: dil/README.md, "The IosManifest.json reference".
function(_dil_read_ios_manifest)
    # A variant with no IosManifest.<variant>.json of its own takes the plain one,
    # its identity suffixed (dil_variants.cmake).
    # Manifest.json with IosManifest[.<variant>].json's keys over it (dil_manifest.cmake); the central
    # desktop keys (sizes, single_instance) mean nothing here and are left alone.
    dil_manifest_merge(_json _found _leaf _variant_suffix "IosManifest"
        name id bundle_id description icon category copyright devices orientations status_bar usage
        allow_http files_visible background_modes file_associations launch_color)
    get_filename_component(_dir_name "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    string(TOLOWER "${_dir_name}" _dir_id)
    string(REGEX REPLACE "[^a-z0-9]+" "" _dir_id "${_dir_id}")
    if(NOT _found)
        message(FATAL_ERROR "DIL: no Manifest.json or ${_leaf} in ${CMAKE_CURRENT_SOURCE_DIR}: build.sh --platform ios "
                            "requires one (tools/linux/make-manifests.py --ios writes it from the MacManifest.json)")
    endif()

    _dil_ios_json(_name "${_json}" name "${PROJECT_NAME}")
    _dil_ios_json(_id "${_json}" id "org.dil.${_dir_id}")
    _dil_ios_json(_bundle "${_json}" bundle_id "${_id}")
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
    _dil_ios_json(_description "${_json}" description "${_name}")
    _dil_ios_json(_icon "${_json}" icon "")
    _dil_ios_json(_category "${_json}" category "public.app-category.utilities")
    if(NOT _category MATCHES "^public\\.app-category\\.[a-z-]+$")
        message(FATAL_ERROR "${_leaf}: category \"${_category}\" is an LSApplicationCategoryType "
                            "(public.app-category.productivity, ...)")
    endif()
    _dil_ios_json(_copyright "${_json}" copyright "")
    _dil_ios_json(_devices "${_json}" devices "both")
    if(NOT _devices MATCHES "^(iphone|ipad|both)$")
        message(FATAL_ERROR "${_leaf}: devices is \"iphone\", \"ipad\" or \"both\"")
    endif()
    _dil_ios_json(_status "${_json}" status_bar "default")
    if(NOT _status MATCHES "^(default|light|dark|hidden)$")
        message(FATAL_ERROR "${_leaf}: status_bar is \"default\" (follows the app's own light or dark), \"light\", \"dark\" or \"hidden\"")
    endif()
    _dil_ios_json(_launch "${_json}" launch_color "")
    if(_launch AND NOT _launch MATCHES "^#[0-9A-Fa-f]{6}$")
        message(FATAL_ERROR "${_leaf}: launch_color is \"#RRGGBB\"")
    endif()
    set(_http FALSE)
    string(JSON _h ERROR_VARIABLE _err GET "${_json}" allow_http)
    if(NOT _err AND (_h STREQUAL "ON" OR _h STREQUAL "true" OR _h STREQUAL "TRUE"))
        set(_http TRUE)
    endif()
    set(_files FALSE)
    string(JSON _f ERROR_VARIABLE _err GET "${_json}" files_visible)
    if(NOT _err AND (_f STREQUAL "ON" OR _f STREQUAL "true" OR _f STREQUAL "TRUE"))
        set(_files TRUE)
    endif()

    # Orientations per idiom (Q11): all four on an iPad, portrait and both landscapes on an iPhone.
    _dil_ios_orientations(_o_phone "${_json}" iphone "portrait;landscape_left;landscape_right" "${_leaf}")
    _dil_ios_orientations(_o_pad "${_json}" ipad "portrait;portrait_upside_down;landscape_left;landscape_right" "${_leaf}")

    # The usage strings TCC shows (and without which the app is killed on first use).
    set(_usage "")
    string(JSON _ut ERROR_VARIABLE _err TYPE "${_json}" usage)
    if(NOT _err)
        if(NOT _ut STREQUAL "OBJECT")
            message(FATAL_ERROR "${_leaf}: usage is { \"camera\": \"why\", \"microphone\": ..., \"photos\": ..., "
                                "\"bluetooth\": ..., \"local_network\": ... }")
        endif()
        string(JSON _un LENGTH "${_json}" usage)
        if(_un GREATER 0)
            math(EXPR _ulast "${_un} - 1")
            foreach(_i RANGE ${_ulast})
                string(JSON _k MEMBER "${_json}" usage ${_i})
                if(NOT _k MATCHES "^(camera|microphone|photos|bluetooth|local_network)$")
                    message(FATAL_ERROR "${_leaf}: usage.${_k}: the usages are camera, microphone, photos, bluetooth "
                                        "and local_network")
                endif()
                string(JSON _txt GET "${_json}" usage ${_k})
                if(_txt STREQUAL "")
                    message(FATAL_ERROR "${_leaf}: usage.${_k} needs the sentence the permission prompt shows")
                endif()
                list(APPEND _usage "${_k}=${_txt}")
            endforeach()
        endif()
    endif()

    # Background modes: none by default; "audio" (playback) and "bluetooth-central" are the two DIL knows.
    set(_bg "")
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" background_modes)
    if(NOT _err AND _n GREATER 0)
        math(EXPR _last "${_n} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _m GET "${_json}" background_modes ${_i})
            if(NOT _m MATCHES "^(audio|bluetooth-central|fetch|processing)$")
                message(FATAL_ERROR "${_leaf}: background_modes[${_i}] \"${_m}\": audio, bluetooth-central, fetch or processing")
            endif()
            list(APPEND _bg "${_m}")
        endforeach()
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

    set(DILIOS_JSON        "${_json}"        PARENT_SCOPE)
    set(DILIOS_LEAF        "${_leaf}"        PARENT_SCOPE)
    set(DILIOS_NAME        "${_name}"        PARENT_SCOPE)
    set(DILIOS_ID          "${_bundle}"      PARENT_SCOPE)
    set(DILIOS_DESCRIPTION "${_description}" PARENT_SCOPE)
    set(DILIOS_ICON        "${_icon}"        PARENT_SCOPE)
    set(DILIOS_CATEGORY    "${_category}"    PARENT_SCOPE)
    set(DILIOS_COPYRIGHT   "${_copyright}"   PARENT_SCOPE)
    set(DILIOS_DEVICES     "${_devices}"     PARENT_SCOPE)
    set(DILIOS_STATUS      "${_status}"      PARENT_SCOPE)
    set(DILIOS_LAUNCH      "${_launch}"      PARENT_SCOPE)
    set(DILIOS_HTTP        "${_http}"        PARENT_SCOPE)
    set(DILIOS_FILES       "${_files}"       PARENT_SCOPE)
    set(DILIOS_O_PHONE     "${_o_phone}"     PARENT_SCOPE)
    set(DILIOS_O_PAD       "${_o_pad}"       PARENT_SCOPE)
    set(DILIOS_USAGE       "${_usage}"       PARENT_SCOPE)
    set(DILIOS_BG          "${_bg}"          PARENT_SCOPE)
    set(DILIOS_ASSOC       "${_assoc}"       PARENT_SCOPE)
endfunction()

# The Info.plist, from the manifest and the version.
function(_dil_ios_plist out exe version version_code)
    _dil_xml_escape(_name "${DILIOS_NAME}")
    _dil_xml_escape(_copy "${DILIOS_COPYRIGHT}")
    set(_p "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n")
    string(APPEND _p "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n")
    string(APPEND _p "<plist version=\"1.0\">\n<dict>\n")
    macro(_kv k v)
        string(APPEND _p "\t<key>${k}</key>\n\t<string>${v}</string>\n")
    endmacro()
    macro(_kb k v)
        string(APPEND _p "\t<key>${k}</key>\n\t<${v}/>\n")
    endmacro()
    macro(_ka k)
        string(APPEND _p "\t<key>${k}</key>\n\t<array>\n")
        foreach(_item IN LISTS ARGN)
            string(APPEND _p "\t\t<string>${_item}</string>\n")
        endforeach()
        string(APPEND _p "\t</array>\n")
    endmacro()
    _kv(CFBundleDevelopmentRegion "en")
    _kv(CFBundleExecutable "${exe}")
    _kv(CFBundleIdentifier "${DILIOS_ID}")
    _kv(CFBundleInfoDictionaryVersion "6.0")
    _kv(CFBundleName "${_name}")
    _kv(CFBundleDisplayName "${_name}")
    _kv(CFBundlePackageType "APPL")
    _kv(CFBundleShortVersionString "${version}")
    _kv(CFBundleVersion "${version_code}")
    _kv(LSApplicationCategoryType "${DILIOS_CATEGORY}")
    _kv(MinimumOSVersion "16.0")
    _kv(NSHumanReadableCopyright "${_copy}")
    _kb(LSRequiresIPhoneOS true)
    # iPhone and iPad in one app: UIDeviceFamily 1 and 2.
    string(APPEND _p "\t<key>UIDeviceFamily</key>\n\t<array>\n")
    if(DILIOS_DEVICES STREQUAL "iphone" OR DILIOS_DEVICES STREQUAL "both")
        string(APPEND _p "\t\t<integer>1</integer>\n")
    endif()
    if(DILIOS_DEVICES STREQUAL "ipad" OR DILIOS_DEVICES STREQUAL "both")
        string(APPEND _p "\t\t<integer>2</integer>\n")
    endif()
    string(APPEND _p "\t</array>\n")
    _ka(UIRequiredDeviceCapabilities arm64)
    _ka(UISupportedInterfaceOrientations ${DILIOS_O_PHONE})
    _ka(UISupportedInterfaceOrientations~ipad ${DILIOS_O_PAD})
    # The launch screen: the system background (no storyboard, no nib: decision 5). A background colour would be a
    # named colour in an asset catalog, which actool would have to compile (Q5): none, and the first frame follows.
    string(APPEND _p "\t<key>UILaunchScreen</key>\n\t<dict/>\n")
    # The scene-based lifecycle from the start (decision 5): one scene, no storyboard.
    string(APPEND _p "\t<key>UIApplicationSceneManifest</key>\n\t<dict>\n")
    string(APPEND _p "\t\t<key>UIApplicationSupportsMultipleScenes</key>\n\t\t<false/>\n")
    string(APPEND _p "\t\t<key>UISceneConfigurations</key>\n\t\t<dict>\n\t\t\t<key>UIWindowSceneSessionRoleApplication</key>\n\t\t\t<array>\n\t\t\t\t<dict>\n")
    string(APPEND _p "\t\t\t\t\t<key>UISceneConfigurationName</key>\n\t\t\t\t\t<string>Default</string>\n")
    string(APPEND _p "\t\t\t\t\t<key>UISceneDelegateClassName</key>\n\t\t\t\t\t<string>DilSceneDelegate</string>\n")
    string(APPEND _p "\t\t\t\t</dict>\n\t\t\t</array>\n\t\t</dict>\n\t</dict>\n")
    # Status bar: the host sets it per view controller.
    _kb(UIViewControllerBasedStatusBarAppearance true)
    # ProMotion while animating (Q12): without this a phone caps CADisplayLink at 60 Hz.
    _kb(CADisableMinimumFrameDurationOnPhone true)
    _kb(UIStatusBarHidden false)
    # The icons, PNGs named here (Q5).
    string(APPEND _p "\t<key>CFBundleIcons</key>\n\t<dict>\n\t\t<key>CFBundlePrimaryIcon</key>\n\t\t<dict>\n")
    string(APPEND _p "\t\t\t<key>CFBundleIconFiles</key>\n\t\t\t<array>\n\t\t\t\t<string>AppIcon60x60</string>\n\t\t\t</array>\n")
    string(APPEND _p "\t\t\t<key>CFBundleIconName</key>\n\t\t\t<string>AppIcon</string>\n\t\t</dict>\n\t</dict>\n")
    string(APPEND _p "\t<key>CFBundleIcons~ipad</key>\n\t<dict>\n\t\t<key>CFBundlePrimaryIcon</key>\n\t\t<dict>\n")
    string(APPEND _p "\t\t\t<key>CFBundleIconFiles</key>\n\t\t\t<array>\n\t\t\t\t<string>AppIcon60x60</string>\n\t\t\t\t<string>AppIcon76x76</string>\n\t\t\t</array>\n")
    string(APPEND _p "\t\t\t<key>CFBundleIconName</key>\n\t\t\t<string>AppIcon</string>\n\t\t</dict>\n\t</dict>\n")
    foreach(_u IN LISTS DILIOS_USAGE)
        string(REGEX MATCH "^([a-z_]+)=(.*)$" _m "${_u}")
        _dil_xml_escape(_txt "${CMAKE_MATCH_2}")
        if(CMAKE_MATCH_1 STREQUAL "camera")
            _kv(NSCameraUsageDescription "${_txt}")
        elseif(CMAKE_MATCH_1 STREQUAL "microphone")
            _kv(NSMicrophoneUsageDescription "${_txt}")
        elseif(CMAKE_MATCH_1 STREQUAL "photos")
            _kv(NSPhotoLibraryUsageDescription "${_txt}")
            _kv(NSPhotoLibraryAddUsageDescription "${_txt}")
        elseif(CMAKE_MATCH_1 STREQUAL "bluetooth")
            _kv(NSBluetoothAlwaysUsageDescription "${_txt}")
        elseif(CMAKE_MATCH_1 STREQUAL "local_network")
            _kv(NSLocalNetworkUsageDescription "${_txt}")
        endif()
    endforeach()
    # App Transport Security: local networking (a LAN server, an IP address) is always allowed; cleartext HTTP
    # anywhere only when the app says it talks it (decision 12).
    string(APPEND _p "\t<key>NSAppTransportSecurity</key>\n\t<dict>\n\t\t<key>NSAllowsLocalNetworking</key>\n\t\t<true/>\n")
    if(DILIOS_HTTP)
        string(APPEND _p "\t\t<key>NSAllowsArbitraryLoads</key>\n\t\t<true/>\n")
    endif()
    string(APPEND _p "\t</dict>\n")
    if(DILIOS_FILES)
        # Documents in the Files app (Q9), and a document opened in place.
        _kb(UIFileSharingEnabled true)
        _kb(LSSupportsOpeningDocumentsInPlace true)
    endif()
    # BACKGROUND_WORK (D92 stage 4, dil_work_ios.mm): BGTaskScheduler's two identifiers, and the
    # modes their tasks run in.
    set(_bg_all ${DILIOS_BG})
    if(ARG_BACKGROUND_WORK)
        list(APPEND _bg_all fetch processing)
        list(REMOVE_DUPLICATES _bg_all)
        _ka(BGTaskSchedulerPermittedIdentifiers "${DILIOS_ID}.dil.refresh" "${DILIOS_ID}.dil.processing")
    endif()
    # ALARMS: AlarmKit asks the person, with this (D92 stage 4).
    if(ARG_ALARMS)
        _kv(NSAlarmKitUsageDescription "Rings the alarms you set, as a clock does.")
    endif()
    if(_bg_all)
        _ka(UIBackgroundModes ${_bg_all})
    endif()
    if(DILIOS_ASSOC)
        string(APPEND _p "\t<key>CFBundleDocumentTypes</key>\n\t<array>\n")
        set(_exports_i "")
        set(_exports_x "")
        foreach(_a IN LISTS DILIOS_ASSOC)
            string(REPLACE "|" ";" _f "${_a}")
            list(GET _f 0 _ext)
            list(GET _f 1 _aname)
            list(GET _f 2 _mime)
            list(GET _f 3 _uti)
            list(GET _f 4 _role)
            string(SUBSTRING "${_ext}" 1 -1 _bare)
            # iOS matches a document by its type identifier, never by extension: an association with no UTI of its own gets
            # one made for the app (<bundle id>.<extension>), declared as exported and conforming to public.data.
            set(_which _exports_i)
            if(NOT _uti)
                string(TOLOWER "${DILIOS_ID}.${_bare}" _uti)
                set(_which _exports_x)
            endif()
            _dil_xml_escape(_aname "${_aname}")
            string(APPEND _p "\t\t<dict>\n\t\t\t<key>CFBundleTypeName</key>\n\t\t\t<string>${_aname}</string>\n")
            string(APPEND _p "\t\t\t<key>CFBundleTypeRole</key>\n\t\t\t<string>${_role}</string>\n")
            string(APPEND _p "\t\t\t<key>LSHandlerRank</key>\n\t\t\t<string>Alternate</string>\n")
            if(_uti)
                string(APPEND _p "\t\t\t<key>LSItemContentTypes</key>\n\t\t\t<array><string>${_uti}</string></array>\n")
                # The type itself, imported, so Files knows it with no other app declaring it.
                string(APPEND ${_which} "\t\t<dict>\n\t\t\t<key>UTTypeIdentifier</key>\n\t\t\t<string>${_uti}</string>\n")
                string(APPEND ${_which} "\t\t\t<key>UTTypeDescription</key>\n\t\t\t<string>${_aname}</string>\n")
                string(APPEND ${_which} "\t\t\t<key>UTTypeConformsTo</key>\n\t\t\t<array><string>public.data</string></array>\n")
                string(APPEND ${_which} "\t\t\t<key>UTTypeTagSpecification</key>\n\t\t\t<dict>\n")
                string(APPEND ${_which} "\t\t\t\t<key>public.filename-extension</key>\n\t\t\t\t<array><string>${_bare}</string></array>\n")
                if(_mime)
                    string(APPEND ${_which} "\t\t\t\t<key>public.mime-type</key>\n\t\t\t\t<array><string>${_mime}</string></array>\n")
                endif()
                string(APPEND ${_which} "\t\t\t</dict>\n\t\t</dict>\n")
            endif()
            string(APPEND _p "\t\t</dict>\n")
        endforeach()
        string(APPEND _p "\t</array>\n")
        if(_exports_i)
            string(APPEND _p "\t<key>UTImportedTypeDeclarations</key>\n\t<array>\n${_exports_i}\t</array>\n")
        endif()
        if(_exports_x)
            string(APPEND _p "\t<key>UTExportedTypeDeclarations</key>\n\t<array>\n${_exports_x}\t</array>\n")
        endif()
    endif()
    # dil_app(... LINKS / SHARE_IN): the schemes, and the share extension's (dil_inbound.cmake).
    dil_inbound_apple_url_types(_url_types "${DILIOS_ID}" TRUE)
    string(APPEND _p "${_url_types}")
    string(APPEND _p "</dict>\n</plist>\n")
    set(${out} "${_p}" PARENT_SCOPE)
endfunction()

# The privacy manifest: small, and required for the "required reason" APIs DIL uses -- file
# timestamps (stat), disk space, the system boot time, and UserDefaults-equivalents. No tracking, no collected data.
function(_dil_ios_privacy out)
    set(_e "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n")
    string(APPEND _e "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n")
    string(APPEND _e "<plist version=\"1.0\">\n<dict>\n")
    string(APPEND _e "\t<key>NSPrivacyTracking</key>\n\t<false/>\n")
    string(APPEND _e "\t<key>NSPrivacyTrackingDomains</key>\n\t<array/>\n")
    string(APPEND _e "\t<key>NSPrivacyCollectedDataTypes</key>\n\t<array/>\n")
    string(APPEND _e "\t<key>NSPrivacyAccessedAPITypes</key>\n\t<array>\n")
    foreach(_t "NSPrivacyAccessedAPICategoryFileTimestamp|C617.1" "NSPrivacyAccessedAPICategoryDiskSpace|E174.1"
               "NSPrivacyAccessedAPICategorySystemBootTime|35F9.1")
        string(REPLACE "|" ";" _f "${_t}")
        list(GET _f 0 _cat)
        list(GET _f 1 _reason)
        string(APPEND _e "\t\t<dict>\n\t\t\t<key>NSPrivacyAccessedAPIType</key>\n\t\t\t<string>${_cat}</string>\n")
        string(APPEND _e "\t\t\t<key>NSPrivacyAccessedAPITypeReasons</key>\n\t\t\t<array><string>${_reason}</string></array>\n\t\t</dict>\n")
    endforeach()
    string(APPEND _e "\t</array>\n</dict>\n</plist>\n")
    set(${out} "${_e}" PARENT_SCOPE)
endfunction()

# The entitlements a device build is signed with: only what the manifest's usages ask for. A free Personal Team's
# profile carries none of the special ones; get-task-allow is what a development build needs to be debugged.
function(_dil_ios_entitlements out)
    set(_e "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n")
    string(APPEND _e "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n")
    string(APPEND _e "<plist version=\"1.0\">\n<dict>\n")
    string(APPEND _e "\t<key>get-task-allow</key>\n\t<true/>\n")
    # Universal Links' associated domains and the share extension's app group (dil_inbound.cmake).
    dil_inbound_ios_entitlements(_inbound_ent "${DILIOS_ID}")
    string(APPEND _e "${_inbound_ent}")
    # PUSH: what the embedded profile grants (D92 stage 4).
    if(DILIOS_APS_ENV)
        string(APPEND _e "\t<key>aps-environment</key>\n\t<string>${DILIOS_APS_ENV}</string>\n")
    endif()
    string(APPEND _e "</dict>\n</plist>\n")
    set(${out} "${_e}" PARENT_SCOPE)
endfunction()

function(_dil_app_ios)
    cmake_parse_arguments(ARG "SQL;PDFIUM;FILE_PROVIDER;RESULT_ACTIVITY;REGEX;REGEX_UNICODE;NOTIFICATIONS;BACKGROUND_WORK;DOWNLOADS;PUSH;ALARMS"
        "NAMESPACE;STYLE;MAX_LAYOUT_PASSES;REQUEST_NAMESPACE;QUERY_NAMESPACE;COLORS;FONT_SIZES;VERSION_NAME;VERSION_CODE;PUSH_CONFIG;SQLITE"
        "SOURCES;DIL;REQUESTS;QUERIES;ROUTES;ASSETS;ICONS;FONTS;INCLUDES;PREVIEW_HARNESS;SHARED_LIBS;EXTERNAL_SUBDIRS;LIBS;DEFINES"
        ${ARGN})

    if(ARG_QUERIES)
        set(ARG_SQL TRUE)
    endif()
    _dil_notify_work_flags()
    # PUSH: APNs, its profile and environment (D92 stage 4).
    _dil_apple_push_profile("${ARG_PUSH}" "${ARG_PUSH_CONFIG}" DILIOS_PUSH_PROFILE DILIOS_APS_ENV)
    if(NOT ARG_DIL)
        message(FATAL_ERROR "dil_app(): DIL <file.dil>... is required, and the first one is the app's screen.")
    endif()
    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "ui")
    endif()

    _dil_read_ios_manifest()
    # The version: VERSION_NAME / VERSION_CODE, else the merged manifest's
    # (Manifest.json, or this platform's own), else project(VERSION), else 0.0.0.
    dil_manifest_version(ARG_VERSION_NAME ARG_VERSION_CODE "${DILIOS_JSON}")

    # TCC kills an app that uses the camera, the microphone, the photo library or Bluetooth without its usage
    # string: refuse to build one. The Android manifest's permissions say what the app uses.
    set(_am "${CMAKE_CURRENT_SOURCE_DIR}/AndroidManifest.xml")
    if(DIL_APP_VARIANT AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/AndroidManifest.${DIL_APP_VARIANT}.xml")
        set(_am "${CMAKE_CURRENT_SOURCE_DIR}/AndroidManifest.${DIL_APP_VARIANT}.xml")
    endif()
    if(EXISTS "${_am}")
        file(READ "${_am}" _amx)
        set(_have "")
        foreach(_u IN LISTS DILIOS_USAGE)
            string(REGEX MATCH "^([a-z_]+)=" _m "${_u}")
            list(APPEND _have "${CMAKE_MATCH_1}")
        endforeach()
        foreach(_need "camera|android.permission.CAMERA" "microphone|android.permission.RECORD_AUDIO"
                      "bluetooth|android.permission.BLUETOOTH")
            string(REPLACE "|" ";" _nf "${_need}")
            list(GET _nf 0 _usage_key)
            list(GET _nf 1 _perm)
            if(_amx MATCHES "${_perm}" AND NOT _usage_key IN_LIST _have)
                message(FATAL_ERROR "${DILIOS_LEAF}: the app's Android manifest uses ${_perm}, so iOS needs its usage "
                                    "string: \"usage\": { \"${_usage_key}\": \"why the app needs it\" } (an app that "
                                    "uses it without one is killed on first use)")
            endif()
        endforeach()
    endif()

    set(_gen "${CMAKE_BINARY_DIR}/gen")
    file(MAKE_DIRECTORY "${_gen}")
    set(_target main)
    # The executable inside the bundle: the app's name with nothing a shell would trip on.
    string(REGEX REPLACE "[^A-Za-z0-9_.-]" "" _exe "${DILIOS_NAME}")
    if(_exe STREQUAL "")
        set(_exe "${PROJECT_NAME}")
    endif()

    # --- the identity, as a header the host includes ------------------------
    _dil_c_escape(_c_name "${DILIOS_NAME}")
    _dil_c_escape(_c_id   "${DILIOS_ID}")
    _dil_c_escape(_c_ver  "${ARG_VERSION_NAME}")
    set(_sb 0)
    if(DILIOS_STATUS STREQUAL "light")
        set(_sb 1)
    elseif(DILIOS_STATUS STREQUAL "dark")
        set(_sb 2)
    elseif(DILIOS_STATUS STREQUAL "hidden")
        set(_sb 3)
    endif()
    set(_fv 0)
    if(DILIOS_FILES)
        set(_fv 1)
    endif()
    set(_h "// Generated by dil_app() from ${DILIOS_LEAF}. Do not edit.\n#pragma once\n\n")
    string(APPEND _h "#define DIL_IOS_APP_NAME \"${_c_name}\"\n#define DIL_IOS_APP_ID \"${_c_id}\"\n")
    string(APPEND _h "#define DIL_IOS_VERSION \"${_c_ver}\"\n#define DIL_IOS_VERSION_CODE ${ARG_VERSION_CODE}\n")
    string(APPEND _h "#define DIL_IOS_STATUS_BAR ${_sb}\n#define DIL_IOS_FILES_VISIBLE ${_fv}\n")
    file(WRITE "${_gen}/dil_ios_app.h.tmp" "${_h}")
    configure_file("${_gen}/dil_ios_app.h.tmp" "${_gen}/dil_ios_app.h" COPYONLY)

    # --- Info.plist, the privacy manifest and the entitlements -------------------
    _dil_ios_plist(_plist "${_exe}" "${ARG_VERSION_NAME}" "${ARG_VERSION_CODE}")
    file(WRITE "${_gen}/Info.plist.tmp" "${_plist}")
    configure_file("${_gen}/Info.plist.tmp" "${_gen}/Info.plist" COPYONLY)
    _dil_ios_privacy(_priv)
    file(WRITE "${_gen}/PrivacyInfo.xcprivacy.tmp" "${_priv}")
    configure_file("${_gen}/PrivacyInfo.xcprivacy.tmp" "${_gen}/PrivacyInfo.xcprivacy" COPYONLY)
    _dil_ios_entitlements(_ent)
    file(WRITE "${_gen}/entitlements.plist.tmp" "${_ent}")
    configure_file("${_gen}/entitlements.plist.tmp" "${_gen}/entitlements.plist" COPYONLY)

    # --- the icon ------------------------------------------------------------------
    # The manifest's icon, else the Android launcher icon the app already has, else DIL's own; sips (always on a
    # Mac) makes the sizes: 60 pt at 2x and 3x for the iPhone, 76 pt at 2x and 83.5 pt at 2x for the iPad.
    set(_icon_src "${DIL_ROOT}/linux/default-icon.png")
    if(DILIOS_ICON)
        get_filename_component(_icon_abs "${DILIOS_ICON}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(NOT EXISTS "${_icon_abs}" OR NOT _icon_abs MATCHES "\\.[Pp][Nn][Gg]$")
            message(FATAL_ERROR "${DILIOS_LEAF}: icon ${DILIOS_ICON} must be an existing .png")
        endif()
        set(_icon_src "${_icon_abs}")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
        set(_icon_src "${CMAKE_CURRENT_SOURCE_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
    endif()
    # Which picture that was, for a store build: its asset catalog is made from the same one
    # (tools/ios/store-ios.sh).
    file(WRITE "${_gen}/icon-source.txt" "${_icon_src}")
    set(_icons "")
    foreach(_ic "AppIcon60x60@2x:120" "AppIcon60x60@3x:180" "AppIcon76x76@2x:152" "AppIcon83.5x83.5@2x:167")
        string(REPLACE ":" ";" _if "${_ic}")
        list(GET _if 0 _iname)
        list(GET _if 1 _isize)
        set(_iout "${_gen}/icons/${_iname}.png")
        add_custom_command(
            OUTPUT  "${_iout}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_gen}/icons"
            COMMAND sips -s format png -z ${_isize} ${_isize} "${_icon_src}" --out "${_iout}"
            DEPENDS "${_icon_src}"
            COMMENT "the ${_isize} px icon for ${DILIOS_ID}"
            VERBATIM)
        list(APPEND _icons "${_iout}")
    endforeach()

    # --- the asset pack ------------------------------------------------------------
    set(_pak "${CMAKE_BINARY_DIR}/dil.assets")

    # --- the target ------------------------------------------------------------------
    add_executable(${_target} MACOSX_BUNDLE
        ${ARG_SOURCES}
        "${DIL_ROOT}/app/dil_app_ios.mm"
        ${_icons}
        "${_gen}/PrivacyInfo.xcprivacy"
        "${_pak}")
    set_source_files_properties(${_icons} "${_gen}/PrivacyInfo.xcprivacy" "${_pak}" PROPERTIES MACOSX_PACKAGE_LOCATION "")
    # PUSH: the profile, as embedded.mobileprovision at the bundle's top (D92 stage 4).
    if(DILIOS_PUSH_PROFILE)
        configure_file("${DILIOS_PUSH_PROFILE}" "${_gen}/embedded.mobileprovision" COPYONLY)
        target_sources(${_target} PRIVATE "${_gen}/embedded.mobileprovision")
        set_source_files_properties("${_gen}/embedded.mobileprovision" PROPERTIES MACOSX_PACKAGE_LOCATION "")
    endif()
    # SHARE_IN: Share.appex in PlugIns (dil_inbound.cmake).
    dil_inbound_ios_share_extension(${_target} "${DILIOS_ID}" "${DILIOS_NAME}" "${ARG_VERSION_NAME}" "${ARG_VERSION_CODE}")
    set_source_files_properties("${_pak}" PROPERTIES GENERATED TRUE)

    target_include_directories(${_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_gen}")
    if(ARG_INCLUDES)
        target_include_directories(${_target} PRIVATE ${ARG_INCLUDES})
    endif()
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:CXX,OBJCXX>:${DIL_SIZE_FLAGS}>)
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:C>:${DIL_SIZE_FLAGS_C}>)
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_compile_definitions(${_target} PRIVATE DIL_UI_NS=${ARG_NAMESPACE} ${DIL_IOS_DEFINITIONS} ${_dil_feature_defs})
    target_compile_features(${_target} PRIVATE cxx_std_17)
    target_link_options(${_target} PRIVATE ${DIL_LINK_FLAGS} -flto=full)
    target_link_libraries(${_target} PRIVATE ${DIL_IOS_FRAMEWORKS})
    set_target_properties(${_target} PROPERTIES
        OUTPUT_NAME "${_exe}"
        MACOSX_BUNDLE_INFO_PLIST "${_gen}/Info.plist"
        BUILD_WITH_INSTALL_RPATH TRUE
        INSTALL_RPATH "@executable_path/Frameworks"
        XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "NO")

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

    # PDFium: a static library for the device or the simulator, linked into the executable (iOS takes no loose
    # dylib in a bundle; decision on I3: a static archive needs no embedded framework).
    set(_frameworks "")
    if(ARG_PDFIUM)
        dil_add_pdfium_ios(${_target})
    endif()
    foreach(_lib IN LISTS ARG_SHARED_LIBS)
        if(_lib MATCHES "\\.dylib$")
            message(WARNING "dil_app(): ${_lib}: iOS takes no loose dylib in a bundle; link it as a static library (LIBS)")
        endif()
    endforeach()

    # OCR: the models in the bundle's tessdata/ (D92 stage 4).
    dil_ocr_models(_ocr_models)
    foreach(_m IN LISTS _ocr_models)
        target_sources(${_target} PRIVATE "${_m}")
        set_source_files_properties("${_m}" PROPERTIES MACOSX_PACKAGE_LOCATION tessdata)
    endforeach()

    # VIDEO: FFmpeg's libraries, each an embedded framework (the user's pick, D92 stage 4), copied into
    # the bundle's Frameworks (build-ios.sh signs each there) and opened at run time.
    dil_video_beside(_video_fw)
    foreach(_fw IN LISTS _video_fw)
        if(IS_DIRECTORY "${_fw}" AND _fw MATCHES "\\.framework$")
            get_filename_component(_fw_name "${_fw}" NAME)
            add_custom_command(TARGET ${_target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_directory "${_fw}" "$<TARGET_BUNDLE_DIR:${_target}>/Frameworks/${_fw_name}"
                VERBATIM)
        endif()
    endforeach()

    # ALARMS: AlarmKit's bridge, weak-linked so the app runs before iOS 26 (D92 stage 4).
    if(ARG_ALARMS)
        target_sources(${_target} PRIVATE "${DIL_ROOT}/alarm/dil_alarmkit.swift")
        set_target_properties(${_target} PROPERTIES Swift_LANGUAGE_VERSION 5)
        target_link_options(${_target} PRIVATE "-Wl,-weak_framework,AlarmKit" "-Wl,-weak_framework,AppIntents"
                                               "-Wl,-weak_framework,SwiftUI")
    endif()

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

    # The same screens in the desktop preview (dil-preview): not part of this build, asked for with
    # `cmake --build <dir> --target preview` (tools/preview.sh). It runs on the Mac, not on the phone.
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

    set_source_files_properties("${DIL_ROOT}/app/dil_app_ios.mm" PROPERTIES
        OBJECT_DEPENDS "${_gen}/theme.dil.h;${_gen}/dil_ios_app.h")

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
        COMMENT "packing ${DILIOS_ID}'s assets"
        VERBATIM)
    add_dependencies(${_target} dilc_host)

    set(DIL_IOS_TARGET "${_target}" CACHE INTERNAL "")
    set(DIL_IOS_ID "${DILIOS_ID}" CACHE INTERNAL "")
    set(DIL_IOS_EXE "${_exe}" CACHE INTERNAL "")
    set(DIL_IOS_APP_NAME "${DILIOS_NAME}" CACHE INTERNAL "")
endfunction()
