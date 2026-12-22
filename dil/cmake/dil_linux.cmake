# dil_app() for Linux.
#
# Included by dil/CMakeLists.txt. Builds <id> from the same arguments dil_android_app() takes: the
# executable, the app's identity from LinuxManifest.json (a generated header), and the files that must sit
# beside it (dil.assets). `build.sh --platform linux` (tools/linux/build-linux.sh) then assembles the folder
# and the AppImage.
#
# Only meaningful with DIL_PLATFORM=linux (the toolchain file dil/cmake/linux-clang.cmake sets it).

if(NOT DIL_PLATFORM STREQUAL "linux")
    return()
endif()

# What every Linux target is built with: the Android build's size flags, which the NDK's clang and this
# clang both take. DIL_SIZE_FLAGS came from dil/CMakeLists.txt.
set(DIL_LINK_FLAGS
    -Wl,--gc-sections -Wl,--icf=all -Wl,--build-id=none -Wl,--hash-style=gnu
    -Wl,-z,noexecstack -Wl,--exclude-libs,ALL)

# Definitions every Linux target gets, and what dil_support inherits from it.
# DIL_GPU_DISPATCH + DIL_HAVE_VULKAN: GL (through EGL) and Vulkan in one binary, picked at start (--renderer).
set(DIL_LINUX_DEFINITIONS DIL_LINUX=1 _GNU_SOURCE DIL_GPU_DISPATCH DIL_HAVE_VULKAN)

# C string literal contents: backslashes and quotes escaped (dil_windows.cmake has the same; it is inert here).
if(NOT COMMAND _dil_c_escape)
    function(_dil_c_escape out text)
        string(REPLACE "\\" "\\\\" _t "${text}")
        string(REPLACE "\"" "\\\"" _t "${_t}")
        set(${out} "${_t}" PARENT_SCOPE)
    endfunction()
endif()

function(_dil_linux_json out json path default)
    string(JSON _v ERROR_VARIABLE _err GET "${json}" ${path})
    if(_err OR _v STREQUAL "")
        set(${out} "${default}" PARENT_SCOPE)
    else()
        set(${out} "${_v}" PARENT_SCOPE)
    endif()
endfunction()

# Reads and checks LinuxManifest[.<variant>].json and sets the DILLX_* variables in the caller's scope.
# docs: dil/README.md, "The LinuxManifest.json reference".
function(_dil_read_linux_manifest)
    # A variant with no LinuxManifest.<variant>.json of its own takes the plain one,
    # its identity suffixed (dil_variants.cmake).
    # Manifest.json with LinuxManifest[.<variant>].json's keys over it (dil_manifest.cmake).
    dil_manifest_merge(_json _found _leaf _variant_suffix "LinuxManifest"
        name id description icon categories mime_types single_instance min_size default_size
        file_associations comment keywords desktop_id)
    get_filename_component(_dir_name "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    string(TOLOWER "${_dir_name}" _dir_id)
    string(REGEX REPLACE "[^a-z0-9]+" "" _dir_id "${_dir_id}")
    if(NOT _found)
        message(STATUS "DIL: no Manifest.json or ${_leaf} in ${CMAKE_CURRENT_SOURCE_DIR}; using defaults "
                       "(id org.dil.${_dir_id}). tools/linux/make-manifests.py derives one from the WindowsManifest.json.")
    endif()

    _dil_linux_json(_name "${_json}" name "${PROJECT_NAME}")
    _dil_linux_json(_id "${_json}" id "org.dil.${_dir_id}")
    if(_variant_suffix)
        dil_variant_segment(_vs)
        set(_name "${_name} (${DIL_APP_VARIANT})")
        set(_id "${_id}.${_vs}")
    endif()
    # Reverse-DNS: it is the Wayland app_id, the .desktop file's name and the D-Bus name.
    if(NOT _id MATCHES "^[A-Za-z_][A-Za-z0-9_-]*(\\.[A-Za-z_][A-Za-z0-9_-]*)+$")
        message(FATAL_ERROR "${_leaf}: id \"${_id}\" must be reverse-DNS (org.example.App): it is the Wayland app_id, "
                            "the .desktop file's name and the D-Bus name")
    endif()
    # The .desktop file a launcher or dock knows the app by (dil::taskbar_progress's LauncherEntry): the id's,
    # unless the app is installed under another name. A variant's is suffixed as its id is.
    _dil_linux_json(_desktop_id "${_json}" desktop_id "${_id}")
    if(_variant_suffix AND NOT _desktop_id STREQUAL _id)
        set(_desktop_id "${_desktop_id}.${_vs}")
    endif()
    if(NOT _desktop_id MATCHES "^[A-Za-z0-9_.-]+$")
        message(FATAL_ERROR "${_leaf}: desktop_id \"${_desktop_id}\" is the .desktop file's name without \".desktop\" "
                            "(letters, digits, '.', '_' and '-')")
    endif()
    _dil_linux_json(_description "${_json}" description "${_name}")
    _dil_linux_json(_icon "${_json}" icon "")
    _dil_linux_json(_categories "${_json}" categories "Utility;")

    set(_single FALSE)
    string(JSON _s ERROR_VARIABLE _err GET "${_json}" single_instance)
    if(NOT _err AND (_s STREQUAL "ON" OR _s STREQUAL "true" OR _s STREQUAL "TRUE"))
        set(_single TRUE)
    endif()

    set(_min_w 320)
    set(_min_h 400)
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" min_size)
    if(NOT _err)
        if(NOT _n EQUAL 2)
            message(FATAL_ERROR "${_leaf}: min_size is [width, height] in dp")
        endif()
        string(JSON _min_w GET "${_json}" min_size 0)
        string(JSON _min_h GET "${_json}" min_size 1)
    endif()
    set(_def_w 1024)
    set(_def_h 720)
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" default_size)
    if(NOT _err)
        if(NOT _n EQUAL 2)
            message(FATAL_ERROR "${_leaf}: default_size is [width, height] in dp")
        endif()
        string(JSON _def_w GET "${_json}" default_size 0)
        string(JSON _def_h GET "${_json}" default_size 1)
    endif()
    foreach(_v _min_w _min_h _def_w _def_h)
        if(NOT ${_v} MATCHES "^[0-9]+$" OR ${_v} LESS 100)
            message(FATAL_ERROR "${_leaf}: sizes are whole numbers of dp, 100 or more")
        endif()
    endforeach()
    if(_def_w LESS _min_w OR _def_h LESS _min_h)
        message(FATAL_ERROR "${_leaf}: default_size is smaller than min_size")
    endif()

    # The MIME types the app opens: from mime_types, and from file_associations' "mime".
    set(_mimes "")
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" mime_types)
    if(NOT _err AND _n GREATER 0)
        math(EXPR _last "${_n} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _m GET "${_json}" mime_types ${_i})
            list(APPEND _mimes "${_m}")
        endforeach()
    endif()
    set(_assoc "")
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" file_associations)
    if(NOT _err AND _n GREATER 0)
        math(EXPR _last "${_n} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _ext ERROR_VARIABLE _e1 GET "${_json}" file_associations ${_i} extension)
            string(JSON _aname ERROR_VARIABLE _e2 GET "${_json}" file_associations ${_i} name)
            string(JSON _mime ERROR_VARIABLE _e3 GET "${_json}" file_associations ${_i} mime)
            if(_e1 OR NOT _ext MATCHES "^\\.[A-Za-z0-9]+$")
                message(FATAL_ERROR "${_leaf}: file_associations[${_i}] needs an \"extension\" like \".epub\"")
            endif()
            if(_e2)
                set(_aname "${_ext} file")
            endif()
            if(_e3)
                set(_mime "")
            else()
                list(APPEND _mimes "${_mime}")
            endif()
            list(APPEND _assoc "${_ext}|${_aname}|${_mime}")
        endforeach()
    endif()
    list(REMOVE_DUPLICATES _mimes)

    set(DILLX_JSON        "${_json}"        PARENT_SCOPE)
    set(DILLX_LEAF        "${_leaf}"        PARENT_SCOPE)
    set(DILLX_NAME        "${_name}"        PARENT_SCOPE)
    set(DILLX_ID          "${_id}"          PARENT_SCOPE)
    set(DILLX_DESKTOP_ID  "${_desktop_id}"  PARENT_SCOPE)
    set(DILLX_DESCRIPTION "${_description}" PARENT_SCOPE)
    set(DILLX_ICON        "${_icon}"        PARENT_SCOPE)
    set(DILLX_CATEGORIES  "${_categories}"  PARENT_SCOPE)
    set(DILLX_MIMES       "${_mimes}"       PARENT_SCOPE)
    set(DILLX_ASSOC       "${_assoc}"       PARENT_SCOPE)
    set(DILLX_SINGLE      "${_single}"      PARENT_SCOPE)
    set(DILLX_MIN_W       "${_min_w}"       PARENT_SCOPE)
    set(DILLX_MIN_H       "${_min_h}"       PARENT_SCOPE)
    set(DILLX_DEF_W       "${_def_w}"       PARENT_SCOPE)
    set(DILLX_DEF_H       "${_def_h}"       PARENT_SCOPE)
endfunction()

# The Wayland protocol bindings: dil/tools/linux/wl_scan.py over the vendored XMLs, once per build tree.
function(_dil_linux_wayland_protocols out_sources out_dir)
    set(_dir "${CMAKE_BINARY_DIR}/gen/wl")
    set(_xml_dir "${DIL_ROOT}/third_party/wayland-protocols")
    file(GLOB _xmls "${_xml_dir}/*.xml")
    list(SORT _xmls)
    set(_srcs "")
    foreach(_x IN LISTS _xmls)
        get_filename_component(_n "${_x}" NAME_WE)
        string(REPLACE "-" "_" _n "${_n}")
        list(APPEND _srcs "${_dir}/dil_wl_${_n}.cpp")
    endforeach()
    find_program(_dil_python NAMES python3 python REQUIRED)
    add_custom_command(
        OUTPUT  ${_srcs} "${_dir}/dil_wl_protocols.h"
        COMMAND "${_dil_python}" "${DIL_ROOT}/tools/linux/wl_scan.py" "${_dir}" ${_xmls}
        DEPENDS ${_xmls} "${DIL_ROOT}/tools/linux/wl_scan.py"
        COMMENT "wayland protocol bindings"
        VERBATIM)
    set(${out_sources} "${_srcs}" PARENT_SCOPE)
    set(${out_dir} "${_dir}" PARENT_SCOPE)
endfunction()

function(_dil_app_linux)
    cmake_parse_arguments(ARG "SQL;PDFIUM;FILE_PROVIDER;RESULT_ACTIVITY;REGEX;REGEX_UNICODE;NOTIFICATIONS;BACKGROUND_WORK;DOWNLOADS;PUSH;ALARMS"
        "NAMESPACE;STYLE;MAX_LAYOUT_PASSES;REQUEST_NAMESPACE;QUERY_NAMESPACE;COLORS;FONT_SIZES;VERSION_NAME;VERSION_CODE;PUSH_CONFIG;SQLITE"
        "SOURCES;DIL;REQUESTS;QUERIES;ROUTES;ASSETS;ICONS;FONTS;INCLUDES;PREVIEW_HARNESS;SHARED_LIBS;EXTERNAL_SUBDIRS;LIBS;DEFINES"
        ${ARGN})

    if(ARG_QUERIES)
        set(ARG_SQL TRUE)
    endif()
    _dil_notify_work_flags()
    # CAMERA (dil_windows_optin.cmake parses it): dil::platform::capture_photo() through V4L2
    # (dil_camera_v4l2.cpp, D92 stage 4).
    if(DIL_CAMERA)
        list(APPEND _dil_feature_defs DIL_CAMERA=1)
    endif()
    if(NOT ARG_DIL)
        message(FATAL_ERROR "dil_app(): DIL <file.dil>... is required, and the first one is the app's screen.")
    endif()
    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "ui")
    endif()

    _dil_read_linux_manifest()
    # The version: VERSION_NAME / VERSION_CODE, else the merged manifest's
    # (Manifest.json, or this platform's own), else project(VERSION), else 0.0.0.
    dil_manifest_version(ARG_VERSION_NAME ARG_VERSION_CODE "${DILLX_JSON}")

    set(_gen "${CMAKE_BINARY_DIR}/gen")
    file(MAKE_DIRECTORY "${_gen}")
    set(_target main)

    # --- the identity, as a header the host includes ------------------------
    _dil_c_escape(_c_name "${DILLX_NAME}")
    _dil_c_escape(_c_id   "${DILLX_ID}")
    _dil_c_escape(_c_desktop_id "${DILLX_DESKTOP_ID}")
    _dil_c_escape(_c_ver  "${ARG_VERSION_NAME}")
    if(DILLX_SINGLE)
        set(_single_int 1)
    else()
        set(_single_int 0)
    endif()
    set(_h "// Generated by dil_app() from ${DILLX_LEAF}. Do not edit.\n#pragma once\n\n")
    string(APPEND _h "#define DIL_LINUX_APP_NAME \"${_c_name}\"\n#define DIL_LINUX_APP_ID \"${_c_id}\"\n")
    string(APPEND _h "#define DIL_LINUX_VERSION \"${_c_ver}\"\n#define DIL_LINUX_VERSION_CODE ${ARG_VERSION_CODE}\n")
    string(APPEND _h "#define DIL_LINUX_SINGLE_INSTANCE ${_single_int}\n")
    string(APPEND _h "#define DIL_LINUX_DESKTOP_ID \"${_c_desktop_id}\"\n")
    string(APPEND _h "#define DIL_LINUX_MIN_W ${DILLX_MIN_W}\n#define DIL_LINUX_MIN_H ${DILLX_MIN_H}\n")
    string(APPEND _h "#define DIL_LINUX_DEFAULT_W ${DILLX_DEF_W}\n#define DIL_LINUX_DEFAULT_H ${DILLX_DEF_H}\n")
    file(WRITE "${_gen}/dil_linux_app.h.tmp" "${_h}")
    configure_file("${_gen}/dil_linux_app.h.tmp" "${_gen}/dil_linux_app.h" COPYONLY)

    # --- the icon set and the .desktop file -------------------------------------
    # The manifest's icon, else the Android launcher icon the app already has, else DIL's own.
    set(_icon_src "${DIL_ROOT}/linux/default-icon.png")
    if(DILLX_ICON)
        get_filename_component(_icon_abs "${DILLX_ICON}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(NOT EXISTS "${_icon_abs}" OR NOT _icon_abs MATCHES "\\.[Pp][Nn][Gg]$")
            message(FATAL_ERROR "${DILLX_LEAF}: icon ${DILLX_ICON} must be an existing .png")
        endif()
        set(_icon_src "${_icon_abs}")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
        set(_icon_src "${CMAKE_CURRENT_SOURCE_DIR}/res/mipmap-xxxhdpi/ic_launcher.png")
    endif()
    set(_icons "${CMAKE_BINARY_DIR}/icons")
    add_custom_command(
        OUTPUT  "${_icons}/icon.png"
        COMMAND "${DILC_EXE}" --png-to-icons "${_icon_src}" "${_icons}"
        DEPENDS "${_icon_src}" "${DILC_EXE}" dilc_host
        COMMENT "icons for ${DILLX_ID}"
        VERBATIM)
    add_custom_target(dil_icons ALL DEPENDS "${_icons}/icon.png")

    # <id>.desktop: what a launcher reads. Exec names the binary; the AppImage's AppRun and
    # `--install-desktop` rewrite it to the path it lives at.
    set(_cats "${DILLX_CATEGORIES}")
    if(NOT _cats MATCHES ";$")
        string(APPEND _cats ";")
    endif()
    set(_desktop "[Desktop Entry]\nType=Application\nVersion=1.5\nName=${DILLX_NAME}\nComment=${DILLX_DESCRIPTION}\n")
    # dil_app(... LINKS myapp:) (dil_inbound.cmake): the app handles x-scheme-handler/myapp, and takes
    # URLs (%U: files then arrive as file:// URIs, which the host turns back into paths).
    set(_mimes ${DILLX_MIMES})
    dil_inbound_schemes(_schemes)
    foreach(_s IN LISTS _schemes)
        list(APPEND _mimes "x-scheme-handler/${_s}")
    endforeach()
    if(_schemes)
        string(APPEND _desktop "Exec=${DILLX_ID} %U\n")
    elseif(DILLX_MIMES)
        string(APPEND _desktop "Exec=${DILLX_ID} %F\n")
    else()
        string(APPEND _desktop "Exec=${DILLX_ID}\n")
    endif()
    string(APPEND _desktop "Icon=${DILLX_ID}\nTerminal=false\nStartupNotify=true\nCategories=${_cats}\nStartupWMClass=${DILLX_ID}\n")
    if(_mimes)
        string(JOIN ";" _mime_joined ${_mimes})
        string(APPEND _desktop "MimeType=${_mime_joined};\n")
    endif()
    string(APPEND _desktop "X-AppImage-Version=${ARG_VERSION_NAME}\n")
    file(WRITE "${_gen}/${DILLX_ID}.desktop.tmp" "${_desktop}")
    configure_file("${_gen}/${DILLX_ID}.desktop.tmp" "${_gen}/${DILLX_ID}.desktop" COPYONLY)

    # --- the target ------------------------------------------------------------
    _dil_linux_wayland_protocols(_wl_srcs _wl_dir)
    add_executable(${_target}
        ${ARG_SOURCES}
        "${DIL_ROOT}/app/dil_app_linux.cpp")

    target_include_directories(${_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_gen}")
    if(ARG_INCLUDES)
        target_include_directories(${_target} PRIVATE ${ARG_INCLUDES})
    endif()
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${DIL_SIZE_FLAGS}>)
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:C>:${DIL_SIZE_FLAGS_C}>)
    target_compile_definitions(${_target} PRIVATE DIL_UI_NS=${ARG_NAMESPACE} ${DIL_LINUX_DEFINITIONS} ${_dil_feature_defs})
    target_compile_features(${_target} PRIVATE cxx_std_17)
    target_link_options(${_target} PRIVATE ${DIL_LINK_FLAGS} -flto=full)
    # Only libc, libm, libdl, libpthread, librt: everything else is dlopen()ed (tools/linux/check-glibc.sh).
    target_link_libraries(${_target} PRIVATE m dl pthread rt)
    set_target_properties(${_target} PROPERTIES OUTPUT_NAME "${DILLX_ID}" ENABLE_EXPORTS OFF)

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
    # dil_support (made by dil_add_ui) needs the generated bindings too.
    target_sources(dil_support PRIVATE ${_wl_srcs})
    target_include_directories(dil_support PRIVATE "${_wl_dir}")
    # The Wayland host includes the generated header: built after it, and (an app on an installed DIL)
    # kept out of the shared dil_support with it -- the gen dirs go with the sources that wait on them.
    set_property(SOURCE "${DIL_ROOT}/support/linux/dil_desktop_wayland.cpp" TARGET_DIRECTORY dil_support
                 APPEND PROPERTY OBJECT_DEPENDS "${_wl_dir}/dil_wl_protocols.h")
    set_property(TARGET dil_support APPEND PROPERTY DIL_SS_PAIRED_INCLUDES "${_wl_dir}")

    # DIL's built-in shaders as SPIR-V, made by dilc for the Vulkan backend.
    set(_vk_dir "${CMAKE_BINARY_DIR}/gen/vk")
    add_custom_command(
        OUTPUT  "${_vk_dir}/dil_spirv_builtins.h"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_vk_dir}"
        COMMAND "${DILC_EXE}" --spirv-builtins "${_vk_dir}/dil_spirv_builtins.h"
        DEPENDS "${DILC_EXE}" dilc_host
        COMMENT "dilc --spirv-builtins"
        VERBATIM)
    set_source_files_properties("${DIL_ROOT}/render/dil_vulkan.cpp" "${DIL_ROOT}/render/dil_gradient.cpp"
                                "${DIL_ROOT}/render/dil_layer_fx.cpp" "${DIL_ROOT}/render/dil_box_shadow.cpp"
                                "${DIL_ROOT}/render/dil_text_sdf.cpp" PROPERTIES
        OBJECT_DEPENDS "${_vk_dir}/dil_spirv_builtins.h")
    target_include_directories(dil_support PRIVATE "${_vk_dir}")
    set_property(TARGET dil_support APPEND PROPERTY DIL_SS_PAIRED_INCLUDES "${_vk_dir}")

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

    # PDFium: libpdfium.so beside the binary (rpath $ORIGIN); the folder and the AppImage get a copy.
    set(_beside "")
    if(ARG_PDFIUM)
        dil_add_pdfium_linux(${_target} _pdfium_so)
        list(APPEND _beside "${_pdfium_so}")
    endif()
    foreach(_lib IN LISTS ARG_SHARED_LIBS)
        if(_lib MATCHES "\\.so$" AND NOT _lib MATCHES "android")
            list(APPEND _beside "${_lib}")
        endif()
    endforeach()
    dil_video_beside(_video_lines)
    list(APPEND _beside ${_video_lines})
    # OCR: the models in tessdata/ beside the program (a folder, dil_ship.txt's way; D92 stage 4).
    dil_ocr_models(_ocr_models)
    if(_ocr_models)
        list(GET _ocr_models 0 _ocr_first)
        get_filename_component(_ocr_dir "${_ocr_first}" DIRECTORY)
        file(APPEND "${CMAKE_BINARY_DIR}/gen/dil_ship.txt" "tessdata\t${_ocr_dir}\n")
    endif()
    string(JOIN "\n" _text ${_beside})
    file(WRITE "${_gen}/dil_shared_libs.txt" "${_text}\n")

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

    set_source_files_properties("${DIL_ROOT}/app/dil_app_linux.cpp" PROPERTIES
        OBJECT_DEPENDS "${_gen}/theme.dil.h;${_gen}/dil_linux_app.h")

    # --- the assets, packed after dilc has listed them ---------------------------
    get_target_property(_srcs ${_target} SOURCES)
    set(_gen_deps "")
    foreach(_s IN LISTS _srcs)
        if(_s MATCHES "/gen/[^/]*\\.(dil|req|qry)\\.cpp$")
            list(APPEND _gen_deps "${_s}")
        endif()
    endforeach()
    set(_pak "${CMAKE_BINARY_DIR}/dil.assets")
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
        COMMENT "packing ${DILLX_ID}'s assets"
        VERBATIM)
    add_custom_target(dil_assets ALL DEPENDS "${_pak}")
    add_dependencies(${_target} dilc_host)

    set(DIL_LINUX_TARGET "${_target}" CACHE INTERNAL "")
    set(DIL_LINUX_ID "${DILLX_ID}" CACHE INTERNAL "")
endfunction()
