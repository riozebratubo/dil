# dil_app() for Windows.
#
# Included by dil/CMakeLists.txt. Builds <id>.exe from the same arguments
# dil_android_app() takes: the exe, a generated resource script (version info,
# icon, DILASSETS, the application manifest), the app's identity from
# WindowsManifest.json, and the run-time libraries that must sit beside it
# (pdfium.dll). `build.ps1 -Platform windows` then copies and zips.
#
# Only meaningful with DIL_PLATFORM=windows (build.ps1 passes it, with the
# toolchain file in dil/cmake/); the include is inert otherwise.

if(NOT DIL_PLATFORM STREQUAL "windows")
    return()
endif()

enable_language(RC)

# ---------------------------------------------------------------------------
# The size flags, for this compiler (dil/CMakeLists.txt set the Android ones)
# ---------------------------------------------------------------------------

if(DIL_TOOLCHAIN_COMPILER STREQUAL "msvc")
    set(DIL_SIZE_FLAGS   /O1 /GL /GR- /EHs-c- /Zc:threadSafeInit- /GS /Gy /Gw /utf-8 /permissive-)
    set(DIL_SIZE_FLAGS_C /O1 /GL /GS /Gy /Gw)
    set(DIL_LINK_FLAGS   /LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO /MANIFEST:NO)
else()
    # clang-cl: -Oz is the NDK's flag too, but clang-cl only takes it behind
    # /clang:. LTO needs the linker named. /GS is the stack protector.
    set(DIL_SIZE_FLAGS
        /clang:-Oz -flto=full -fuse-ld=lld
        /GR- /EHs-c- /Zc:threadSafeInit- /GS /Gy /Gw /Oy /utf-8
        /clang:-fmerge-all-constants)
    set(DIL_SIZE_FLAGS_C /clang:-Oz -flto=full -fuse-ld=lld /GS /Gy /Gw /Oy)
    set(DIL_LINK_FLAGS   /OPT:REF /OPT:ICF /INCREMENTAL:NO /DEBUG:NONE /MANIFEST:NO)
endif()

# A shipping build with a PDB beside the exe, for reading a crash under a
# debugger (an app's suite passes it). Off by default.
option(DIL_WINDOWS_SYMBOLS "Windows: emit CodeView debug info and a PDB" OFF)
if(DIL_DEBUG)
    # The debug build: /Od, CodeView in the objects (/Z7, so
    # no shared .pdb is written by parallel compiles), a full PDB beside the exe,
    # no LTO or folding, frame pointers kept; dil/debug/dil.natvis goes in the
    # PDB, so Visual Studio shows DIL's types readably with no setup.
    #
    # clang-cl writes DWARF too (-gdwarf beside /Z7; lld-link's /DEBUG:DWARF
    # keeps it in the exe): LLDB reads DIL's classes whole from DWARF, while
    # its NativePDB reader leaves dil::Item and others incomplete (LLDB 20's
    # lldb-dap even died on them). Visual Studio reads the
    # PDB. An MSVC build has the PDB alone, with those limits (Q8).
    if(DIL_TOOLCHAIN_COMPILER STREQUAL "msvc")
        set(DIL_SIZE_FLAGS   /Od /Z7 /GR- /EHs-c- /Zc:threadSafeInit- /GS /utf-8 /permissive- /DDIL_DEBUG_BUILD=1)
        set(DIL_SIZE_FLAGS_C /Od /Z7 /GS /DDIL_DEBUG_BUILD=1)
        set(_dil_dwarf_link "")
    else()
        set(DIL_SIZE_FLAGS   /Od /Z7 /clang:-gdwarf /clang:-fstandalone-debug -fuse-ld=lld /GR- /EHs-c- /Zc:threadSafeInit- /GS /Oy- /utf-8 /DDIL_DEBUG_BUILD=1)
        set(DIL_SIZE_FLAGS_C /Od /Z7 /clang:-gdwarf /clang:-fstandalone-debug -fuse-ld=lld /GS /Oy- /DDIL_DEBUG_BUILD=1)
        set(_dil_dwarf_link /DEBUG:DWARF)
    endif()
    set(DIL_LINK_FLAGS /DEBUG:FULL ${_dil_dwarf_link} /OPT:NOREF /OPT:NOICF /INCREMENTAL:NO /MANIFEST:NO
                       "/NATVIS:${DIL_ROOT}/debug/dil.natvis")
elseif(DIL_WINDOWS_SYMBOLS)
    list(APPEND DIL_SIZE_FLAGS /Z7)
    list(APPEND DIL_SIZE_FLAGS_C /Z7)
    list(REMOVE_ITEM DIL_LINK_FLAGS /DEBUG:NONE)
    list(APPEND DIL_LINK_FLAGS /DEBUG:FULL)
endif()

# Definitions every Windows target gets: the lean headers, no min/max macros,
# the exception-free STL, and the two switches that make dil_support a
# shipping host (both graphics backends behind dil::gpu, assets from the exe).
set(DIL_WINDOWS_DEFINITIONS
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS _HAS_EXCEPTIONS=0
    DIL_GPU_DISPATCH DIL_SHIPPING_ASSETS DIL_HAVE_D3D11
    # The STL's hand-vectorised std::find / count / reverse / min / max (vector_algorithms.obj,
    # 24 KB in every exe) left out: the plain loops are what DIL's short ranges want anyway.
    _USE_STD_VECTOR_ALGORITHMS=0)

# "1.2.3" -> "1,2,3,0"
function(_dil_win_version_quad out name)
    if(name MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
        set(${out} "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0" PARENT_SCOPE)
    elseif(name MATCHES "^([0-9]+)\\.([0-9]+)")
        set(${out} "${CMAKE_MATCH_1},${CMAKE_MATCH_2},0,0" PARENT_SCOPE)
    else()
        set(${out} "0,0,0,0" PARENT_SCOPE)
    endif()
endfunction()

# A JSON string field, with a default. Errors name the file and the field.
function(_dil_win_json out json path default)
    string(JSON _v ERROR_VARIABLE _err GET "${json}" ${path})
    if(_err OR _v STREQUAL "")
        set(${out} "${default}" PARENT_SCOPE)
    else()
        set(${out} "${_v}" PARENT_SCOPE)
    endif()
endfunction()

# C string literal contents: backslashes and quotes escaped.
function(_dil_c_escape out text)
    string(REPLACE "\\" "\\\\" _t "${text}")
    string(REPLACE "\"" "\\\"" _t "${_t}")
    set(${out} "${_t}" PARENT_SCOPE)
endfunction()

# RC string contents: quotes doubled.
function(_dil_rc_escape out text)
    string(REPLACE "\"" "\"\"" _t "${text}")
    string(REPLACE "\\" "\\\\" _t "${_t}")
    set(${out} "${_t}" PARENT_SCOPE)
endfunction()

# Reads and checks WindowsManifest[.<variant>].json (docs: dil/README.md,
# "The WindowsManifest.json reference"), and sets the DILWIN_* variables in the
# caller's scope.
function(_dil_read_windows_manifest)
    # Manifest.json with WindowsManifest[.<variant>].json's keys over it
    # (dil_manifest.cmake); a key outside the list is a typo worth naming. A
    # variant with no WindowsManifest.<variant>.json of its own takes the
    # plain one and its name, suffixed (dil_variants.cmake).
    dil_manifest_merge(_json _found _leaf _variant_suffix "WindowsManifest"
        name id publisher description icon single_instance elevated min_size default_size file_associations)
    if(NOT _found)
        message(FATAL_ERROR
            "dil_app(): building for Windows needs a Manifest.json or a ${_leaf} in "
            "${CMAKE_CURRENT_SOURCE_DIR}: at least {\"name\": \"My App\", \"id\": \"myapp\"}.")
    endif()

    get_filename_component(_dir_name "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
    string(TOLOWER "${_dir_name}" _default_id)
    _dil_win_json(_name "${_json}" name "${PROJECT_NAME}")
    _dil_win_json(_id "${_json}" id "${_default_id}")
    if(_variant_suffix)
        dil_variant_label(_vl)
        set(_name "${_name} (${DIL_APP_VARIANT})")
        set(_id "${_id}-${_vl}")
    endif()
    if(NOT _id MATCHES "^[A-Za-z][A-Za-z0-9._-]*$")
        message(FATAL_ERROR "${_leaf}: id \"${_id}\" must start with a letter and hold only "
                            "letters, digits, '.', '_' and '-' -- it names the data folder")
    endif()
    _dil_win_json(_publisher "${_json}" publisher "")
    _dil_win_json(_description "${_json}" description "${_name}")
    _dil_win_json(_icon "${_json}" icon "")

    set(_single FALSE)
    string(JSON _s ERROR_VARIABLE _err GET "${_json}" single_instance)
    if(NOT _err)
        if(_s STREQUAL "ON" OR _s STREQUAL "true" OR _s STREQUAL "TRUE")
            set(_single TRUE)
        endif()
    endif()

    # "elevated": true -- the exe asks for administrator when it starts (UAC):
    # requireAdministrator instead of asInvoker in its manifest. For a tool
    # that writes HKLM or Program Files (an installer), not for an app.
    set(_elevated FALSE)
    string(JSON _s ERROR_VARIABLE _err GET "${_json}" elevated)
    if(NOT _err)
        if(_s STREQUAL "ON" OR _s STREQUAL "true" OR _s STREQUAL "TRUE")
            set(_elevated TRUE)
        endif()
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

    # File associations: [{"extension": ".epub", "name": "EPUB book", "mime": "..."}]
    set(_assoc "")
    string(JSON _n ERROR_VARIABLE _err LENGTH "${_json}" file_associations)
    if(NOT _err AND _n GREATER 0)
        math(EXPR _last "${_n} - 1")
        foreach(_i RANGE ${_last})
            string(JSON _ext  ERROR_VARIABLE _e1 GET "${_json}" file_associations ${_i} extension)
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
            endif()
            list(APPEND _assoc "${_ext}|${_aname}|${_mime}")
        endforeach()
    endif()

    set(DILWIN_JSON        "${_json}"        PARENT_SCOPE)
    set(DILWIN_LEAF        "${_leaf}"        PARENT_SCOPE)
    set(DILWIN_NAME        "${_name}"        PARENT_SCOPE)
    set(DILWIN_ID          "${_id}"          PARENT_SCOPE)
    set(DILWIN_PUBLISHER   "${_publisher}"   PARENT_SCOPE)
    set(DILWIN_DESCRIPTION "${_description}" PARENT_SCOPE)
    set(DILWIN_ICON        "${_icon}"        PARENT_SCOPE)
    set(DILWIN_SINGLE      "${_single}"      PARENT_SCOPE)
    set(DILWIN_ELEVATED    "${_elevated}"    PARENT_SCOPE)
    set(DILWIN_MIN_W       "${_min_w}"       PARENT_SCOPE)
    set(DILWIN_MIN_H       "${_min_h}"       PARENT_SCOPE)
    set(DILWIN_DEF_W       "${_def_w}"       PARENT_SCOPE)
    set(DILWIN_DEF_H       "${_def_h}"       PARENT_SCOPE)
    set(DILWIN_ASSOC       "${_assoc}"       PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# dil_app() on Windows
# ---------------------------------------------------------------------------

function(_dil_app_windows)
    cmake_parse_arguments(ARG "SQL;PDFIUM;FILE_PROVIDER;RESULT_ACTIVITY;REGEX;REGEX_UNICODE;NOTIFICATIONS;BACKGROUND_WORK;DOWNLOADS;PUSH;ALARMS"
        "NAMESPACE;STYLE;MAX_LAYOUT_PASSES;REQUEST_NAMESPACE;QUERY_NAMESPACE;COLORS;FONT_SIZES;VERSION_NAME;VERSION_CODE;PUSH_CONFIG;SQLITE"
        "SOURCES;DIL;REQUESTS;QUERIES;ROUTES;ASSETS;ICONS;FONTS;INCLUDES;PREVIEW_HARNESS;SHARED_LIBS;EXTERNAL_SUBDIRS;LIBS;DEFINES"
        ${ARGN})

    if(ARG_QUERIES)
        set(ARG_SQL TRUE)
    endif()
    # Notifications and background work (dil/cmake/dil_notify_work.cmake): the same flags as on
    # Android. Here they turn on the host's --dil-task / --dil-notify-tap /
    # --dil-download-done entries and the registration a toast needs; PUSH has
    # no transport on Windows and only implies the other two.
    _dil_notify_work_flags()
    # OPENGL_FALLBACK, CAMERA, SHARE (dil_windows_optin.cmake): in only when asked for.
    dil_windows_optin_definitions(_dil_feature_defs)
    if(NOT ARG_DIL)
        message(FATAL_ERROR "dil_app(): DIL <file.dil>... is required, and the first one is the app's screen.")
    endif()
    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "ui")
    endif()

    _dil_read_windows_manifest()
    # The version: VERSION_NAME / VERSION_CODE, else the merged manifest's
    # (Manifest.json, or this platform's own), else project(VERSION), else 0.0.0.
    dil_manifest_version(ARG_VERSION_NAME ARG_VERSION_CODE "${DILWIN_JSON}")

    set(_gen "${CMAKE_BINARY_DIR}/gen")
    file(MAKE_DIRECTORY "${_gen}")
    # The Android build calls its library `main`, and apps' CMakeLists name it (target_include_directories(main ...)); the exe answers to the same name.
    set(_target main)

    # --- the identity, as a header the host includes ------------------------
    _dil_c_escape(_c_name "${DILWIN_NAME}")
    _dil_c_escape(_c_id   "${DILWIN_ID}")
    _dil_c_escape(_c_pub  "${DILWIN_PUBLISHER}")
    _dil_c_escape(_c_ver  "${ARG_VERSION_NAME}")
    if(DILWIN_SINGLE)
        set(_single_int 1)
    else()
        set(_single_int 0)
    endif()
    set(_h "// Generated by dil_app() from ${DILWIN_LEAF}. Do not edit.\n#pragma once\n\n")
    string(APPEND _h "#define DIL_WIN_APP_NAME \"${_c_name}\"\n#define DIL_WIN_APP_ID \"${_c_id}\"\n")
    string(APPEND _h "#define DIL_WIN_PUBLISHER \"${_c_pub}\"\n#define DIL_WIN_VERSION \"${_c_ver}\"\n")
    string(APPEND _h "#define DIL_WIN_VERSION_CODE ${ARG_VERSION_CODE}\n")
    string(APPEND _h "#define DIL_WIN_SINGLE_INSTANCE ${_single_int}\n")
    string(APPEND _h "#define DIL_WIN_MIN_W ${DILWIN_MIN_W}\n#define DIL_WIN_MIN_H ${DILWIN_MIN_H}\n")
    string(APPEND _h "#define DIL_WIN_DEFAULT_W ${DILWIN_DEF_W}\n#define DIL_WIN_DEFAULT_H ${DILWIN_DEF_H}\n\n")
    list(LENGTH DILWIN_ASSOC _n_assoc)
    string(APPEND _h "struct DilWinAssociation { const char* extension; const char* name; const char* mime; };\n")
    string(APPEND _h "#define DIL_WIN_ASSOCIATION_COUNT ${_n_assoc}\n")
    string(APPEND _h "static const DilWinAssociation kDilWinAssociations[] = {\n")
    foreach(_a IN LISTS DILWIN_ASSOC)
        string(REPLACE "|" ";" _parts "${_a}")
        list(GET _parts 0 _ext)
        list(GET _parts 1 _an)
        list(LENGTH _parts _pl)
        set(_am "")
        if(_pl GREATER 2)
            list(GET _parts 2 _am)
        endif()
        _dil_c_escape(_an "${_an}")
        string(APPEND _h "    { \"${_ext}\", \"${_an}\", \"${_am}\" },\n")
    endforeach()
    string(APPEND _h "    { nullptr, nullptr, nullptr }\n};\n")
    file(WRITE "${_gen}/dil_windows_app.h.tmp" "${_h}")
    configure_file("${_gen}/dil_windows_app.h.tmp" "${_gen}/dil_windows_app.h" COPYONLY)

    # --- the application manifest ------------------------------------------
    # PerMonitorV2 DPI awareness, common controls v6, UTF-8 as the active code
    # page, Windows 10 (and later) declared, no elevation -- unless the manifest
    # says "elevated": true (requireAdministrator).
    # The assembly version is four numbers: "1.0" and "1.2.3" both become them.
    _dil_win_version_quad(_mf_quad "${ARG_VERSION_NAME}")
    string(REPLACE "," "." _mf_version "${_mf_quad}")
    set(_mf "${_gen}/${DILWIN_ID}.exe.manifest")
    if(DILWIN_ELEVATED)
        set(_mf_level "requireAdministrator")
    else()
        set(_mf_level "asInvoker")
    endif()
    file(WRITE "${_mf}.tmp"
"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>
<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">
  <assemblyIdentity type=\"win32\" name=\"${DILWIN_ID}\" version=\"${_mf_version}\" processorArchitecture=\"amd64\"/>
  <description>${DILWIN_DESCRIPTION}</description>
  <dependency>
    <dependentAssembly>
      <assemblyIdentity type=\"win32\" name=\"Microsoft.Windows.Common-Controls\" version=\"6.0.0.0\"
        processorArchitecture=\"*\" publicKeyToken=\"6595b64144ccf1df\" language=\"*\"/>
    </dependentAssembly>
  </dependency>
  <compatibility xmlns=\"urn:schemas-microsoft-com:compatibility.v1\">
    <application>
      <supportedOS Id=\"{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}\"/>
    </application>
  </compatibility>
  <application xmlns=\"urn:schemas-microsoft-com:asm.v3\">
    <windowsSettings>
      <dpiAwareness xmlns=\"http://schemas.microsoft.com/SMI/2016/WindowsSettings\">PerMonitorV2</dpiAwareness>
      <dpiAware xmlns=\"http://schemas.microsoft.com/SMI/2005/WindowsSettings\">true/pm</dpiAware>
      <activeCodePage xmlns=\"http://schemas.microsoft.com/SMI/2019/WindowsSettings\">UTF-8</activeCodePage>
      <longPathAware xmlns=\"http://schemas.microsoft.com/SMI/2016/WindowsSettings\">true</longPathAware>
    </windowsSettings>
  </application>
  <trustInfo xmlns=\"urn:schemas-microsoft-com:asm.v3\">
    <security><requestedPrivileges><requestedExecutionLevel level=\"${_mf_level}\" uiAccess=\"false\"/></requestedPrivileges></security>
  </trustInfo>
</assembly>
")
    configure_file("${_mf}.tmp" "${_mf}" COPYONLY)

    # --- the icon ------------------------------------------------------------
    set(_rc_icon "")
    set(_ico "")
    if(DILWIN_ICON)
        get_filename_component(_icon_abs "${DILWIN_ICON}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(NOT EXISTS "${_icon_abs}")
            message(FATAL_ERROR "${DILWIN_LEAF}: icon ${DILWIN_ICON} does not exist")
        endif()
        get_filename_component(_ext "${_icon_abs}" LAST_EXT)
        string(TOLOWER "${_ext}" _ext)
        if(_ext STREQUAL ".ico")
            set(_ico "${_icon_abs}")
        elseif(_ext STREQUAL ".png")
            set(_ico "${_gen}/${DILWIN_ID}.ico")
            add_custom_command(
                OUTPUT  "${_ico}"
                COMMAND "${DILC_EXE}" --png-to-ico "${_icon_abs}" "${_ico}"
                DEPENDS "${_icon_abs}" "${DILC_EXE}" dilc_host
                COMMENT "icon ${DILWIN_ICON}"
                VERBATIM)
        else()
            message(FATAL_ERROR "${DILWIN_LEAF}: icon must be a .png or an .ico")
        endif()
        file(TO_CMAKE_PATH "${_ico}" _ico)
        set(_rc_icon "1 ICON \"${_ico}\"\n")
    endif()

    # --- the resource script -------------------------------------------------
    _dil_win_version_quad(_quad "${ARG_VERSION_NAME}")
    string(REPLACE "," "." _dotted "${_quad}")
    _dil_rc_escape(_r_name  "${DILWIN_NAME}")
    _dil_rc_escape(_r_pub   "${DILWIN_PUBLISHER}")
    _dil_rc_escape(_r_desc  "${DILWIN_DESCRIPTION}")
    _dil_rc_escape(_r_id    "${DILWIN_ID}")
    set(_pak "${_gen}/${DILWIN_ID}.assets.pak")
    file(TO_CMAKE_PATH "${_pak}" _pak_rc)
    file(TO_CMAKE_PATH "${_mf}" _mf_rc)
    set(_rc "${_gen}/${DILWIN_ID}.rc")
    file(WRITE "${_rc}.tmp"
"// Generated by dil_app(). Do not edit.
${_rc_icon}1 24 \"${_mf_rc}\"
DILASSETS RCDATA \"${_pak_rc}\"

1 VERSIONINFO
 FILEVERSION ${_quad}
 PRODUCTVERSION ${_quad}
 FILEFLAGSMASK 0x3fL
 FILEFLAGS 0x0L
 FILEOS 0x40004L
 FILETYPE 0x1L
 FILESUBTYPE 0x0L
BEGIN
    BLOCK \"StringFileInfo\"
    BEGIN
        BLOCK \"040904b0\"
        BEGIN
            VALUE \"CompanyName\", \"${_r_pub}\"
            VALUE \"FileDescription\", \"${_r_desc}\"
            VALUE \"FileVersion\", \"${_dotted}\"
            VALUE \"InternalName\", \"${_r_id}\"
            VALUE \"OriginalFilename\", \"${_r_id}.exe\"
            VALUE \"ProductName\", \"${_r_name}\"
            VALUE \"ProductVersion\", \"${ARG_VERSION_NAME}\"
        END
    END
    BLOCK \"VarFileInfo\"
    BEGIN
        VALUE \"Translation\", 0x409, 1200
    END
END
")
    configure_file("${_rc}.tmp" "${_rc}" COPYONLY)

    # --- the target ------------------------------------------------------------
    add_executable(${_target} WIN32
        ${ARG_SOURCES}
        "${DIL_ROOT}/app/dil_app_win32.cpp"
        "${_rc}")

    target_include_directories(${_target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${_gen}")
    if(ARG_INCLUDES)
        target_include_directories(${_target} PRIVATE ${ARG_INCLUDES})
    endif()
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${DIL_SIZE_FLAGS}>)
    target_compile_options(${_target} PRIVATE $<$<COMPILE_LANGUAGE:C>:${DIL_SIZE_FLAGS_C}>)
    target_compile_definitions(${_target} PRIVATE DIL_UI_NS=${ARG_NAMESPACE} ${DIL_WINDOWS_DEFINITIONS} ${_dil_feature_defs})
    target_compile_features(${_target} PRIVATE cxx_std_17)
    target_link_options(${_target} PRIVATE ${DIL_LINK_FLAGS})
    # HYBRID_CRT (dil_windows_optin.cmake): the UCRT from Windows, not the exe.
    dil_windows_hybrid_crt(${_target})
    target_link_libraries(${_target} PRIVATE
        user32 gdi32 shell32 ole32 advapi32 dwmapi opengl32 d3d11 dxgi ws2_32 iphlpapi winhttp crypt32 imm32
        mf mfplat mfreadwrite mfuuid runtimeobject uiautomationcore oleaut32 taskschd)
    set_target_properties(${_target} PROPERTIES OUTPUT_NAME "${DILWIN_ID}")

    # Everything below inherits the flags above, so it comes after them.
    set(_ui_extra "")
    if(ARG_STYLE)
        list(APPEND _ui_extra STYLE ${ARG_STYLE})
    endif()
    if(ARG_MAX_LAYOUT_PASSES)
        list(APPEND _ui_extra MAX_LAYOUT_PASSES ${ARG_MAX_LAYOUT_PASSES})
    endif()
    if(ARG_ASSETS)
        list(APPEND _ui_extra ASSETS ${ARG_ASSETS})
    endif()
    if(ARG_ICONS)
        list(APPEND _ui_extra ICONS ${ARG_ICONS})
    endif()
    if(ARG_FONTS)
        list(APPEND _ui_extra FONTS ${ARG_FONTS})
    endif()
    if(ARG_COLORS)
        list(APPEND _ui_extra COLORS ${ARG_COLORS})
    endif()
    if(ARG_FONT_SIZES)
        list(APPEND _ui_extra FONT_SIZES ${ARG_FONT_SIZES})
    endif()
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

    # Run-time libraries that go beside the exe, "name<TAB>file": build.ps1
    # copies them. PDFium's import library links into the exe.
    set(_beside "")
    if(ARG_PDFIUM)
        dil_add_pdfium_preview(${_target} _pdfium_dll)
        list(APPEND _beside "${_pdfium_dll}")
    endif()
    foreach(_lib IN LISTS ARG_SHARED_LIBS)
        # Android's .so packs make no sense here; a .dll named the same way does.
        if(_lib MATCHES "\\.dll$")
            list(APPEND _beside "${_lib}")
        endif()
    endforeach()
    set(_lines "")
    foreach(_lib IN LISTS _beside)
        get_filename_component(_n "${_lib}" NAME)
        list(APPEND _lines "${_n}\t${_lib}")
    endforeach()
    # OCR (dil_ocr.cmake): the models, in tessdata\ beside the exe -- a name
    # with a folder in it, which build-windows.ps1 makes.
    dil_ocr_beside(_ocr_lines)
    list(APPEND _lines ${_ocr_lines})
    dil_video_beside(_video_lines)
    list(APPEND _lines ${_video_lines})
    string(REPLACE ";" "\n" _text "${_lines}")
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

    # dil_app_win32.cpp includes the generated theme header and the identity.
    set_source_files_properties("${DIL_ROOT}/app/dil_app_win32.cpp" PROPERTIES
        OBJECT_DEPENDS "${_gen}/theme.dil.h;${_gen}/dil_windows_app.h")

    # --- the assets, packed after dilc has listed them ---------------------------
    # The .dil.assets lists are written by the dilc runs (their names are not
    # known at configure time), so the pak depends on every generated source.
    get_target_property(_srcs ${_target} SOURCES)
    set(_gen_deps "")
    foreach(_s IN LISTS _srcs)
        if(_s MATCHES "/gen/[^/]*\\.(dil|req|qry)\\.cpp$")
            list(APPEND _gen_deps "${_s}")
        endif()
    endforeach()
    # Fonts marked GLYPHS are packed from the cut dilc makes of them (dil_add_ui).
    get_target_property(_font_cuts ${_target} DIL_FONT_SUBSETS)
    if(NOT _font_cuts)
        set(_font_cuts "")
    endif()
    add_custom_command(
        OUTPUT  "${_pak}"
        COMMAND "${DILC_EXE}" --pack-assets "${_gen}" "${_pak}"
        DEPENDS ${_gen_deps} ${_font_cuts} "${_gen}/cmake_assets.dil.assets" "${DILC_EXE}" dilc_host
        COMMENT "packing ${DILWIN_ID}'s assets"
        VERBATIM)
    # cmake_assets.dil.assets / cmake_fonts.dil.assets exist only when ASSETS or
    # FONTS were named; a missing DEPENDS file would fail the build.
    if(NOT ARG_ASSETS)
        file(WRITE "${_gen}/cmake_assets.dil.assets" "")
    endif()
    set_source_files_properties("${_rc}" PROPERTIES OBJECT_DEPENDS "${_pak};${_mf};${_ico}")

    # dilc_host builds dilc for the machine, wherever the app's toolchain is.
    add_dependencies(${_target} dilc_host)

    set(DIL_WINDOWS_TARGET "${_target}" CACHE INTERNAL "")
    set(DIL_WINDOWS_ID "${DILWIN_ID}" CACHE INTERNAL "")
endfunction()
