#
# dil-preview - the DIL desktop preview host.
#
# A HOST project, like dil/compiler: it is configured and built by
# dil_add_preview() as a nested CMake project with the toolchain cleared, so it
# is x64 Windows even while the app around it is cross-compiled to Android.
#
# Three binaries come out, and the split is deliberate rather than tidy:
#
#   dil_runtime.dll   the DIL runtime, its renderer and the desktop platform glue
#   dil-preview.exe   the window, the device presets, the compiled UI and the
#                     preview's own panel (panel.dil)
#   ui_reload.dll     the previewed screens again, built on demand while it runs
#
# The preview is DIL all the way down. DIL's own draw
# list and font/glyph state live in dil_runtime.dll's statics; a second copy
# inside a hot-reloaded ui_<n>.dll would have its own and silently draw into
# nothing, so there is exactly one copy, in the DLL, and everything else
# imports it. WINDOWS_EXPORT_ALL_SYMBOLS does the exporting, so dil/runtime
# needs no __declspec annotations that Android would have to be taught to
# ignore.
#
# Inputs, all set by dil_add_preview():
#
#   DIL_REPO_ROOT           the tree holding dil/ and third_party/
#   DILC_EXE                the compiler, already built for the host
#   DIL_UI_FILES            the .dil files to compile in
#   DIL_REQ_FILES           optional .req files -- the requests the app declares
#   DIL_ICONS_MANIFEST      optional: the SVGs the app named with ICONS, "name<TAB>file" a line
#   DIL_ICON_FILES          those files, for the rebuild that a change to one starts
#   DIL_COLORS              optional: "argb" reads colour strings with alpha as #aarrggbb
#   DIL_FONTS_TABLE         optional: the generated table of the fonts the app named with
#                            FONTS (dil_fonts.cpp), compiled into the exe alone -- it
#                            hands them to dil_runtime.dll, which keeps them across reloads
#   DIL_REQ_NAMESPACE       the namespace those are generated into (default: req)
#   DIL_QRY_FILES           optional .qry files -- the queries the app runs over dil::sql
#   DIL_QRY_NAMESPACE       the namespace those are generated into (default: qry)
#   DIL_NAV_FILES           optional .nav files -- the app's routes
#   DIL_NAV_LINKS           the app's link prefixes, comma separated (dil_app LINKS)
#   DIL_NAMESPACE           the namespace they are generated into
#   DIL_MAX_LAYOUT_PASSES   optional, passed straight to dilc
#   DIL_FONT_FILE           the .ttf to measure and draw with, if it exists
#   DIL_FONT_DIR            where faces pulled off devices are kept
#   DIL_PREVIEW_SOURCE_ROOT the tree holding tools/, for the font puller
#   DIL_PREVIEW_OUTPUT_DIR  where the .exe and .dll are written
#   DIL_HARNESS_FILES       optional .cpp files defining what the screens' `bind`
#                           expressions and `native` blocks name
#   DIL_EXTRA_INCLUDES      optional include directories for those blocks
#   DIL_WATCH_FILES         the files whose saving triggers a reload
#   DIL_SQL                 optional: build dil::sql (and SQLite) into dil_runtime.dll
#   DIL_REGEX               optional: the regular-expression parser and interpreter,
#                            and dilc told so (--regex): RegExp() over a pattern made
#                            while running
#   DIL_REGEX_UNICODE       optional: DIL_REGEX and Unicode's property tables, for
#                            \p{...} in such a pattern
#   DIL_SQLITE_DIR          ...where sqlite3.c and sqlite3.h are (dil_add_preview() fetched them)
#   DIL_SQLITE_SYSTEM       ...the app runs on Android's own SQLite (SQLITE system):
#                            DIL_SQLITE_DIR is then 3.22.0, Android 9's, built with its options
#                            (sqlite322_defines.txt), the runtime with DIL_SQL_322, and dilc
#                            checks the .qry files with --sqlite android
#   DIL_PDFIUM              optional: link pdfium.dll.lib into dil_runtime.dll and copy
#                            pdfium.dll beside dil-preview.exe (dil/pdfium/dil_pdfium.cmake
#                            fetches both, and the headers, the first time this is asked for)
#   DIL_EXTERNAL_SUBDIRS    optional: directories add_subdirectory()d into this project,
#                            for a harness that calls into an in-tree engine (dil_add_preview()'s
#                            EXTERNAL_SUBDIRS, built here for the host toolchain instead of the NDK's)
#   DIL_EXTERNAL_LIBS       optional: the targets those subdirectories define, linked into
#                            both dil-preview.exe and ui_reload.dll (dil_add_preview()'s LIBS)
#   DIL_AUDIO               optional: dil::audio into dil_runtime.dll, and dilc told
#                            --module audio (dil/cmake/dil_audio.cmake)
#   DIL_AUDIO_FEATURES      ...its words: mp3 ogg flac record ("|" separated)
#   DIL_INBOUND             optional: the app said LINKS or SHARE_IN -- dil::platform's
#                            inbound half into dil_runtime.dll and dilc told --module
#                            inbound (dil/cmake/dil_inbound.cmake); dil-preview's
#                            --link / --share-text / --share-file hand it something
#   DIL_ACCESSIBILITY       optional: the app said ACCESSIBILITY -- dilc keeps Accessible.*
#                            (--accessibility) and the preview window answers Narrator /
#                            VoiceOver; without it the tree --dump-a11y writes is as bare
#                            as the app's (dil/cmake/dil_a11y.cmake)
#   DIL_DYNAMIC             optional: the app said DYNAMIC -- dil::dyn into dil_runtime.dll,
#                            the primitives' table beside it, and dilc told --module dynamic
#                            (dil/cmake/dil_dynamic.cmake); dil-preview's --layout shows a
#                            document and reloads it when it is saved
#   DIL_DYNAMIC_COMPONENTS  ...the components a document may name ("|" separated)
#   DIL_APP_DEFINES         optional: compile definitions set on both dil-preview.exe and
#                            ui_reload.dll (dil_add_preview()'s DEFINES)
#
cmake_minimum_required(VERSION 3.16)
# (DIL_AUDIO_FEATURES arrives "|"-separated on the command line, ";" through the initial cache.)
if(DIL_SQL OR DIL_IMAGE_AVIF OR DIL_AUDIO_FEATURES MATCHES "(^|[|;])(opus|mp3enc)([|;]|$)")
    # sqlite3.c is C, and so are dav1d, libopus (AUDIO opus) and shine (AUDIO mp3enc).
    project(dil_preview CXX C)
else()
    project(dil_preview CXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The Mac: the Cocoa layer, the Metal backend and the platform glue are Objective-C++, compiled
# with ARC. Only dil_runtime has any: the reload unit stays plain C++ (see the check at the bottom).
if(APPLE)
    enable_language(OBJCXX)
endif()

# Linux: the sysroot toolchain links the C++ runtime statically, which is right for a shipped app but not for
# three modules sharing objects (dil-preview, libdil_runtime.so, ui_reload.so): one shared libstdc++ here.
if(DIL_PLATFORM STREQUAL "linux")
    foreach(_v CMAKE_EXE_LINKER_FLAGS CMAKE_SHARED_LINKER_FLAGS CMAKE_MODULE_LINKER_FLAGS)
        string(REPLACE "-static-libstdc++" "" ${_v} "${${_v}}")
        string(REPLACE "-Wl,--as-needed" "" ${_v} "${${_v}}")
    endforeach()
endif()

if(NOT DIL_REPO_ROOT)
    message(FATAL_ERROR "dil-preview: DIL_REPO_ROOT is not set; build it through dil_add_preview()")
endif()
if(NOT DILC_EXE)
    message(FATAL_ERROR "dil-preview: DILC_EXE is not set; build it through dil_add_preview()")
endif()
if(NOT DIL_UI_FILES)
    message(FATAL_ERROR "dil-preview: no .dil files were given")
endif()
if(NOT DIL_NAMESPACE)
    set(DIL_NAMESPACE "ui")
endif()
if(NOT DIL_PREVIEW_OUTPUT_DIR)
    set(DIL_PREVIEW_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bin")
endif()

# An external CMake project the app's harness calls into (dil_android_app()'s
# EXTERNAL_SUBDIRS, mirrored for the host toolchain). Added early so the
# targets it defines exist by the time dil-preview.exe and ui_reload.dll link
# against DIL_EXTERNAL_LIBS, below.
if(DIL_EXTERNAL_SUBDIRS)
    set(_ext_n 0)
    foreach(_extdir IN LISTS DIL_EXTERNAL_SUBDIRS)
        add_subdirectory("${_extdir}" "${CMAKE_BINARY_DIR}/ext/${_ext_n}")
        math(EXPR _ext_n "${_ext_n}+1")
    endforeach()
endif()

set(DIL_DIR   "${DIL_REPO_ROOT}/dil")

# ---------------------------------------------------------------------------
# Codegen
# ---------------------------------------------------------------------------
#
# The preview runs dilc itself rather than sharing the app's generated files:
# the app's are compiled for arm64 with the app's flags, and the two builds must
# not fight over one output directory.

set(_gen "${CMAKE_BINARY_DIR}/gen")
set(_generated "")
set(_gen_headers "")

set(_dilc_extra "")
# Which style's controls; dil_add_preview() passes it.
if(NOT DIL_STYLE)
    set(DIL_STYLE material)
endif()
if(DIL_MAX_LAYOUT_PASSES)
    list(APPEND _dilc_extra --max-layout-passes "${DIL_MAX_LAYOUT_PASSES}")
endif()
if(DIL_REGEX_UNICODE)
    set(DIL_REGEX ON)
endif()
if(DIL_REGEX)
    list(APPEND _dilc_extra --regex)
endif()
# AUDIO (dil/cmake/dil_audio.cmake): the audio elements resolve.
if(DIL_AUDIO)
    list(APPEND _dilc_extra --module audio)
endif()
# LINKS / SHARE_IN (dil/cmake/dil_inbound.cmake): the Inbound element resolves.
if(DIL_INBOUND)
    list(APPEND _dilc_extra --module inbound)
endif()
# SYSTEM_TRAY (dil/cmake/dil_tray.cmake): SystemTrayIcon resolves (controls/tray).
if(DIL_TRAY)
    list(APPEND _dilc_extra --module tray)
endif()
# TASKBAR_PROGRESS (dil/cmake/dil_desktop_system.cmake): Dil.taskbarProgress
# compiles (dilc builtins, gated by the module name).
if(DIL_TASKBAR_PROGRESS)
    list(APPEND _dilc_extra --module taskbar)
endif()
# ACCESSIBILITY (dil/cmake/dil_a11y.cmake): Accessible.* kept, as the app keeps it.
if(DIL_ACCESSIBILITY)
    list(APPEND _dilc_extra --accessibility)
endif()
# IMAGE_WEBP / IMAGE_AVIF / IMAGE_HEIC (dil/cmake/dil_image_formats.cmake): the
# packed pictures in those formats, as the app's dilc takes them.
include("${DIL_DIR}/cmake/dil_image_formats.cmake")
dil_image_formats_dilc_args(_imgf_dilc)
list(APPEND _dilc_extra ${_imgf_dilc})
# DYNAMIC (dil/cmake/dil_dynamic.cmake): Host { } resolves, and each named
# component carries its table for documents.
string(REPLACE "|" ";" DIL_DYNAMIC_COMPONENTS "${DIL_DYNAMIC_COMPONENTS}")
if(DIL_DYNAMIC)
    list(APPEND _dilc_extra --module dynamic)
    foreach(_n IN LISTS DIL_DYNAMIC_COMPONENTS)
        list(APPEND _dilc_extra --dyn "${_n}")
    endforeach()
endif()
# COLORS argb: alpha-first colour order in the app's own files (dilc leaves the
# controls, and the panel, which says --no-app-font, as they are).
if(DIL_COLORS STREQUAL "argb")
    list(APPEND _dilc_extra --argb-colors)
endif()
# FONT_SIZES em: a font size is the em (dilc --em-font-sizes).
if(DIL_FONT_SIZES STREQUAL "em")
    list(APPEND _dilc_extra --em-font-sizes)
endif()

# The Windows SDK's fxc: compiles Direct3D 11's shaders (below) and, through
# dilc --hlsl-fxc, every ShaderEffect, so the preview draws them with either
# renderer.
if(WIN32)
    file(GLOB _fxc_candidates "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/*/x64/fxc.exe")
    list(SORT _fxc_candidates)
    list(REVERSE _fxc_candidates)
    list(GET _fxc_candidates 0 DIL_FXC)
    if(NOT DIL_FXC)
        message(FATAL_ERROR "dil-preview: fxc.exe (the Windows SDK's shader compiler) was not found")
    endif()
    list(APPEND _dilc_extra --hlsl-fxc "${DIL_FXC}")
endif()
# Linux: no Direct3D 11 and no fxc; the preview draws with OpenGL through EGL, over the
# Linux host's display layer (dil/support/linux), built against the sysroot toolchain dil_add_preview() passes.
# The Mac: Metal or OpenGL over the Cocoa layer (dil/support/macos); every ShaderEffect carries
# its MSL (dilc --msl-embed), as the Mac app's do, so --renderer metal draws them.
if(APPLE)
    list(APPEND _dilc_extra --msl-embed)
endif()

if(NOT DIL_REQ_NAMESPACE)
    set(DIL_REQ_NAMESPACE "req")
endif()

# A screen may hold a `Request`, which names a request by its id. dilc is given
# the .req files when it compiles the .dil so the element is checked -- and
# typed -- where it is written.
set(_dilc_req_args "")
foreach(_req IN LISTS DIL_REQ_FILES)
    get_filename_component(_one "${_req}" ABSOLUTE)
    list(APPEND _dilc_req_args --requests "${_one}")
endforeach()
if(_dilc_req_args)
    list(APPEND _dilc_req_args --request-namespace "${DIL_REQ_NAMESPACE}")
endif()

# ...and a `Query`, against the .qry files.
if(NOT DIL_QRY_NAMESPACE)
    set(DIL_QRY_NAMESPACE "qry")
endif()
set(_dilc_qry_args "")
foreach(_qry IN LISTS DIL_QRY_FILES)
    get_filename_component(_one "${_qry}" ABSOLUTE)
    list(APPEND _dilc_qry_args --queries "${_one}")
endforeach()
if(_dilc_qry_args)
    list(APPEND _dilc_qry_args --query-namespace "${DIL_QRY_NAMESPACE}")
    if(DIL_SQLITE_SYSTEM)
        list(APPEND _dilc_qry_args --sqlite android)
    endif()
endif()

# ...and the routes: each .nav compiled into the UI's
# namespace, and every .dil compiled against them.
set(_dilc_nav_args "")
set(_nav_generated "")
set(_nav_links "")
if(DIL_NAV_LINKS)
    set(_nav_links --links "${DIL_NAV_LINKS}")
endif()
foreach(_nav IN LISTS DIL_NAV_FILES)
    get_filename_component(_one   "${_nav}" ABSOLUTE)
    get_filename_component(_nstem "${_nav}" NAME_WE)
    list(APPEND _dilc_nav_args --routes "${_one}")
    add_custom_command(
        OUTPUT  "${_gen}/${_nstem}.nav.h" "${_gen}/${_nstem}.nav.cpp"
        COMMAND "${DILC_EXE}" "${_one}" -o "${_gen}" --namespace "${DIL_NAMESPACE}" ${_nav_links}
        DEPENDS "${_one}" "${DILC_EXE}"
        COMMENT "dilc ${_nstem}.nav (preview)"
        VERBATIM)
    list(APPEND _nav_generated "${_gen}/${_nstem}.nav.h" "${_gen}/${_nstem}.nav.cpp")
    list(APPEND _gen_headers "${_gen}/${_nstem}.nav.h")
endforeach()

foreach(_dil IN LISTS DIL_UI_FILES)
    get_filename_component(_abs  "${_dil}" ABSOLUTE)
    get_filename_component(_stem "${_dil}" NAME_WE)
    get_filename_component(_name "${_dil}" NAME)

    add_custom_command(
        OUTPUT  "${_gen}/${_stem}.dil.h" "${_gen}/${_stem}.dil.cpp"
        COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}" --controls "${DIL_CONTROLS_DIR}" --style "${DIL_STYLE}"
                --namespace "${DIL_NAMESPACE}" ${_dilc_extra} ${_dilc_req_args} ${_dilc_qry_args}
                ${_dilc_nav_args}
        # Every UI file, because one may `import` another, and every .req and .qry,
        # because a Request or a Query element is resolved against them.
        DEPENDS "${_abs}" ${DIL_UI_FILES} ${DIL_REQ_FILES} ${DIL_QRY_FILES} ${DIL_NAV_FILES} "${DILC_EXE}"
        COMMENT "dilc ${_name} (preview)"
        VERBATIM)

    list(APPEND _generated "${_gen}/${_stem}.dil.h" "${_gen}/${_stem}.dil.cpp")
    list(APPEND _gen_headers "${_gen}/${_stem}.dil.h")
endforeach()

# The requests the app declares, compiled the same way. The preview has a real
# backend of its own (WinHTTP), so a .req request works on the desktop from the
# same declaration the phone uses.
set(_req_generated "")
foreach(_req IN LISTS DIL_REQ_FILES)
    get_filename_component(_abs  "${_req}" ABSOLUTE)
    get_filename_component(_stem "${_req}" NAME_WE)
    get_filename_component(_name "${_req}" NAME)

    add_custom_command(
        OUTPUT  "${_gen}/${_stem}.req.h" "${_gen}/${_stem}.req.cpp"
        COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}" --namespace "${DIL_REQ_NAMESPACE}"
        DEPENDS "${_abs}" "${DILC_EXE}"
        COMMENT "dilc ${_name} (preview)"
        VERBATIM)

    list(APPEND _req_generated "${_gen}/${_stem}.req.h" "${_gen}/${_stem}.req.cpp")
    list(APPEND _gen_headers "${_gen}/${_stem}.req.h")
endforeach()

# The queries the app runs, compiled the same way: over the same dil::sql, built
# into dil_runtime.dll with the app's SQL. Each is compiled against the others'
# Databases (--with), as the app's own build does.
if(NOT DIL_QRY_NAMESPACE)
    set(DIL_QRY_NAMESPACE "qry")
endif()
set(_qry_generated "")
set(_qry_engine "")
if(DIL_SQLITE_SYSTEM)
    set(_qry_engine --sqlite android)
endif()
foreach(_qry IN LISTS DIL_QRY_FILES)
    get_filename_component(_abs  "${_qry}" ABSOLUTE)
    get_filename_component(_stem "${_qry}" NAME_WE)
    get_filename_component(_name "${_qry}" NAME)

    set(_with "")
    foreach(_other IN LISTS DIL_QRY_FILES)
        get_filename_component(_other_abs "${_other}" ABSOLUTE)
        if(NOT _other_abs STREQUAL _abs)
            list(APPEND _with --with "${_other_abs}")
        endif()
    endforeach()

    add_custom_command(
        OUTPUT  "${_gen}/${_stem}.qry.h" "${_gen}/${_stem}.qry.cpp"
        COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}" --namespace "${DIL_QRY_NAMESPACE}" ${_with} ${_qry_engine}
        DEPENDS ${DIL_QRY_FILES} "${DILC_EXE}"
        COMMENT "dilc ${_name} (preview)"
        VERBATIM)

    list(APPEND _qry_generated "${_gen}/${_stem}.qry.h" "${_gen}/${_stem}.qry.cpp")
    list(APPEND _gen_headers "${_gen}/${_stem}.qry.h")
endforeach()

# One .dil that imports another includes its generated header, written by a
# different command; saying so keeps a clean build from racing them. The same
# goes for a harness that includes a generated .req.h.
foreach(_f IN LISTS _generated _req_generated _qry_generated _nav_generated)
    if(_f MATCHES "\\.cpp$")
        set_source_files_properties("${_f}" PROPERTIES OBJECT_DEPENDS "${_gen_headers}")
    endif()
endforeach()
foreach(_f IN LISTS DIL_HARNESS_FILES)
    set_source_files_properties("${_f}" PROPERTIES OBJECT_DEPENDS "${_gen_headers}")
endforeach()

# The table the host looks components up in. It includes each <stem>.dil.h, so
# it is compiled with ${_gen} on the include path.
add_custom_command(
    OUTPUT  "${_gen}/dil_ui_registry.cpp"
    COMMAND "${DILC_EXE}" --registry "${_gen}/dil_ui_registry.cpp"
            ${DIL_UI_FILES} --namespace "${DIL_NAMESPACE}"
    DEPENDS ${DIL_UI_FILES} "${DILC_EXE}"
    COMMENT "dilc --registry (preview)"
    VERBATIM)

# The icons the app named with ICONS, compiled into the exe alone. They are
# registered with the runtime by name at start-up; the screens in ui_reload find
# them there, so a reload never carries them and never drops them.
set(_icons_generated "")
if(DIL_ICONS_MANIFEST)
    add_custom_command(
        OUTPUT  "${_gen}/dil_icons.cpp"
        COMMAND "${DILC_EXE}" --compile-icons "${DIL_ICONS_MANIFEST}" -o "${_gen}"
        DEPENDS "${DIL_ICONS_MANIFEST}" ${DIL_ICON_FILES} "${DILC_EXE}"
        COMMENT "dilc icons (preview)"
        VERBATIM)
    set(_icons_generated "${_gen}/dil_icons.cpp")
endif()

# ---------------------------------------------------------------------------
# The preview's own panel
# ---------------------------------------------------------------------------
#
# panel.dil is dil-preview's own UI, not the app's: compiled straight into the
# exe, in its own namespace, never part of DIL_WATCH_FILES or ui_reload -- see
# panel.dil's own comment for why. It uses the same controls and style as
# whatever the app compiled in (DIL_PANEL_CONTROLS, dil_add_preview()'s own
# copy of _dil_controls()'s answer), generated a second time into gen/panelui
# rather than gen/ -- dilc names a control's header after the control, not the
# namespace it was asked for, so the app's `ui`-namespaced label.dil.h and the
# panel's `panelui`-namespaced one cannot share a directory.

set(_panel_gen "${_gen}/panelui")
set(_panel_generated "")
set(_panel_headers "")

# The layout editor's canvas (layout_canvas.dil): a Host,
# so only for an app that said DYNAMIC, whose dilc knows the element.
set(_panel_files "${CMAKE_CURRENT_SOURCE_DIR}/panel.dil")
if(DIL_DYNAMIC)
    list(APPEND _panel_files "${CMAKE_CURRENT_SOURCE_DIR}/layout_canvas.dil")
endif()

foreach(_dil IN LISTS DIL_PANEL_CONTROLS ITEMS ${_panel_files})
    get_filename_component(_abs  "${_dil}" ABSOLUTE)
    get_filename_component(_stem "${_dil}" NAME_WE)
    get_filename_component(_name "${_dil}" NAME)

    # The panel is the preview's, not the app's: an app font the app sets
    # (font::set_app_font) must not restyle it.
    set(_panel_own "")
    if(_name STREQUAL "panel.dil")
        set(_panel_own --no-app-font)
    endif()

    add_custom_command(
        OUTPUT  "${_panel_gen}/${_stem}.dil.h" "${_panel_gen}/${_stem}.dil.cpp"
        COMMAND "${DILC_EXE}" "${_abs}" -o "${_panel_gen}"
                --controls "${DIL_CONTROLS_DIR}" --style "${DIL_STYLE}"
                --namespace panelui ${_dilc_extra} ${_panel_own}
        DEPENDS "${_abs}" "${CMAKE_CURRENT_SOURCE_DIR}/panel_bridge.h"
                "${CMAKE_CURRENT_SOURCE_DIR}/layout_editor_bridge.h" "${DILC_EXE}"
        COMMENT "dilc ${_name} (preview's own panel)"
        VERBATIM)

    list(APPEND _panel_generated "${_panel_gen}/${_stem}.dil.h" "${_panel_gen}/${_stem}.dil.cpp")
    list(APPEND _panel_headers "${_panel_gen}/${_stem}.dil.h")
endforeach()

# DIL_PREVIEW_PANEL: a theme's native blocks that name `ui::` (Toast.show()'s
# look) leave the panel's copy out -- it has no ui::Theme, and the app's look
# is the one to keep.
foreach(_f IN LISTS _panel_generated)
    if(_f MATCHES "\\.cpp$")
        set_source_files_properties("${_f}" PROPERTIES OBJECT_DEPENDS "${_panel_headers}"
                                                       COMPILE_DEFINITIONS DIL_PREVIEW_PANEL)
    endif()
endforeach()

# ---------------------------------------------------------------------------
# Shared settings
# ---------------------------------------------------------------------------
#
# DIL_PREVIEW turns on what a device build must not pay for: the reflection
# tables dilc emits, and a preview's version of sync() that leaves `bind`
# properties to the host (dil_preview.cpp, or panel.dil's own bridge). It is
# PUBLIC, not private to the exe, because it adds a slot to dil::Component's
# vtable -- the DLL and the exe have to agree. Set once here and attached to
# dil_runtime PUBLIC, which the exe inherits.

# DIL_GPU_DISPATCH / DIL_HAVE_D3D11: both graphics backends behind dil::gpu, chosen
# at startup by --renderer. PUBLIC for the same reason.
if(WIN32)
    set(DIL_PREVIEW_DEFS DIL_PREVIEW DIL_GPU_DISPATCH DIL_HAVE_D3D11)
elseif(APPLE)
    # The Mac app's own (dil/cmake/dil_macos.cmake's DIL_MACOS_DEFINITIONS): Metal and GL behind dil::gpu.
    set(DIL_PREVIEW_DEFS DIL_PREVIEW DIL_MACOS=1 DIL_MACOS_DESKTOP=1 DIL_GPU_DISPATCH DIL_HAVE_METAL)
else()
    set(DIL_PREVIEW_DEFS DIL_PREVIEW DIL_LINUX=1 _GNU_SOURCE)
endif()

if(MSVC)
    set(DIL_PREVIEW_WARNINGS /W4 /permissive- /utf-8)
else()
    set(DIL_PREVIEW_WARNINGS -Wall -Wextra)
endif()

# ---------------------------------------------------------------------------
# dil_runtime.dll
# ---------------------------------------------------------------------------

# The document engine (dil::doc).
set(_doc_srcs
    "${DIL_DIR}/doc/dil_html_token.cpp"
    "${DIL_DIR}/doc/dil_html_tree.cpp"
    "${DIL_DIR}/doc/dil_style_syntax.cpp"
    "${DIL_DIR}/doc/dil_style_select.cpp"
    "${DIL_DIR}/doc/dil_style.cpp"
    "${DIL_DIR}/doc/dil_flow.cpp"
    "${DIL_DIR}/doc/dil_layout.cpp"
    "${DIL_DIR}/doc/dil_document.cpp")
add_library(dil_runtime SHARED
    "${DIL_DIR}/render/dil_draw.cpp"      # DIL's own draw list
    "${DIL_DIR}/render/dil_font.cpp"      # faces, the glyph cache and the atlas
    "${DIL_DIR}/render/dil_gl.cpp"        # one of the two places DIL calls a graphics API (OpenGL)
    "${DIL_DIR}/render/dil_gpu.cpp"       # ...dil::gpu's dispatch between them
    "${DIL_DIR}/render/dil_path.cpp"      # flattening, the stroker, the tessellator
    "${DIL_DIR}/render/dil_path_split.cpp" # the graphics work: crossing fills
    "${DIL_DIR}/render/dil_path_dash.cpp"  # dashes
    "${DIL_DIR}/render/dil_path_hit.cpp"   # containsMode
    "${DIL_DIR}/render/dil_path_text.cpp"  # PathText
    "${DIL_DIR}/render/dil_path_stencil.cpp" # fills by stencil and cover (Shape.CurveRenderer)
    "${DIL_DIR}/render/dil_gradient.cpp"   # the graphics work: gradient variant + ramp atlas
    "${DIL_DIR}/render/dil_layer_fx.cpp"   # G4: clipRadius and shader blend modes
    "${DIL_DIR}/render/dil_box_shadow.cpp" # box shadows worked out per pixel
    "${DIL_DIR}/render/dil_text_sdf.cpp"   # distance-field text (Text.DilRendering)
    "${DIL_DIR}/runtime/dil.cpp"
    "${DIL_DIR}/runtime/dil_input.cpp"     # the input queue and routing with grabs
    "${DIL_DIR}/runtime/dil_tap.cpp"       # TapHandler, and so onClicked
    "${DIL_DIR}/runtime/dil_drag.cpp"      # DragHandler
    "${DIL_DIR}/runtime/dil_pinch.cpp"     # PinchHandler
    "${DIL_DIR}/runtime/dil_wheel.cpp"     # WheelHandler and HoverHandler
    "${DIL_DIR}/runtime/dil_mousearea.cpp" # MouseArea, the one input element that is an Item
    "${DIL_DIR}/runtime/dil_drop.cpp"      # Drag and DropArea
    "${DIL_DIR}/runtime/dil_flick.cpp"     # Flickable, and ScrollView on it
    "${DIL_DIR}/runtime/dil_fling.cpp"     # Android's fling curve, for the coast
    "${DIL_DIR}/runtime/dil_scrollbar.cpp" # ScrollBar and ScrollIndicator
    "${DIL_DIR}/runtime/dil_focus.cpp"     # focus, Keys, KeyNavigation, Shortcut
    "${DIL_DIR}/runtime/dil_textbuffer.cpp" # UTF-8, code points, the edit buffer
    "${DIL_DIR}/runtime/dil_validator.cpp" # IntValidator, DoubleValidator, the regex matcher
    "${DIL_DIR}/runtime/dil_textinput.cpp" # TextInput
    "${DIL_DIR}/runtime/dil_input_mask.cpp" # ...its inputMask
    "${DIL_DIR}/runtime/dil_item.cpp"      # Item and Rectangle: x, y, z and anchors
    "${DIL_DIR}/runtime/dil_row.cpp"       # Row and Column
    "${DIL_DIR}/runtime/dil_flow.cpp"      # Flow
    "${DIL_DIR}/runtime/dil_grid.cpp"      # Grid, the positioner
    "${DIL_DIR}/runtime/dil_stack.cpp"     # StackLayout
    "${DIL_DIR}/runtime/dil_toast.cpp"     # Toast.show(), dil::toast
    "${DIL_DIR}/runtime/dil_log.cpp"       # dil::log, and the hook dil/test listens on
    "${DIL_DIR}/runtime/dil_builtins.cpp"  # Math, string and colour functions
    "${DIL_DIR}/runtime/dil_unicode.cpp"   # full case mapping, folding, grapheme clusters
    "${DIL_DIR}/runtime/dil_regex.cpp"     # a regexp's test/search/match/replace/split
    "${DIL_DIR}/runtime/dil_material.cpp"  # Material.color / Material.shade
    "${DIL_DIR}/runtime/dil_timer.cpp"     # Timer, linked only when one is used
    "${DIL_DIR}/runtime/dil_pick.cpp"      # dil::platform file pickers (hooks)
    "${DIL_DIR}/runtime/dil_file_dialog.cpp"   # the FileDialog control's native half
    "${DIL_DIR}/runtime/dil_after.cpp"     # dil::after/every, for an app's C++ -- likewise
    "${DIL_DIR}/runtime/dil_worker.cpp"    # dil::SerialWorker, likewise
    "${DIL_DIR}/runtime/dil_async.cpp"     # dil::async, likewise
    "${DIL_DIR}/runtime/dil_fmt.cpp"       # dil::fmt, likewise
    "${DIL_DIR}/runtime/dil_text.cpp"      # dil::text, likewise
    "${DIL_DIR}/runtime/dil_fs.cpp"        # dil::fs, likewise
    "${DIL_DIR}/runtime/dil_request.cpp"   # ...and Request, the same way
    "${DIL_DIR}/runtime/dil_fontelems.cpp" # FontLoader, FontMetrics, TextMetrics
    "${DIL_DIR}/runtime/dil_rich.cpp"      # RichText, for markup built while it runs
    "${DIL_DIR}/runtime/dil_rich_parse.cpp" # the subset parser, shared with dilc
    "${DIL_DIR}/runtime/dil_rich_md.cpp"   # Markdown into that subset, shared with dilc
    "${DIL_DIR}/runtime/dil_markdown.cpp"  # MarkdownText, for Markdown built while it runs
    "${DIL_DIR}/runtime/dil_image.cpp"     # Image, and the only place DIL calls OpenGL
    "${DIL_DIR}/runtime/dil_png.cpp"       # the decoder dilc uses too
    "${DIL_DIR}/runtime/dil_inflate.cpp"   # ...and the deflate under it, shared with dil/zip
    "${DIL_DIR}/runtime/dil_jpeg.cpp"      # baseline JPEG, DIL's own
    "${DIL_DIR}/runtime/dil_gif.cpp"       # GIF, still and animated
    "${DIL_DIR}/runtime/dil_shape.cpp"     # Shape and ShapePath
    "${DIL_DIR}/runtime/dil_shape_ext.cpp" # the extended path elements, dashes, containsMode
    "${DIL_DIR}/runtime/dil_gradient_item.cpp" # fillGradient and the gradient items
    "${DIL_DIR}/runtime/dil_effects.cpp"   # MultiEffect, the G6 layer.effect kinds
    "${DIL_DIR}/runtime/dil_perspective.cpp" # Rotation.axis, Matrix4x4 (G8)
    "${DIL_DIR}/runtime/dil_shader_effect.cpp" # a ShaderEffect's setup (G5)
    "${DIL_DIR}/runtime/dil_vicon.cpp"     # the painter for SVGs dilc compiled
    "${DIL_DIR}/runtime/dil_glow.cpp"      # RectangularGlow
    "${DIL_DIR}/runtime/dil_rect_shadow.cpp" # RectangularShadow, a Rectangle's layer shadow
    "${DIL_DIR}/runtime/dil_tip.cpp"       # the attached ToolTip's shared host
    "${DIL_DIR}/runtime/dil_anim.cpp"      # `animate`, linked only when something animates
    "${DIL_DIR}/runtime/dil_easing.cpp"    # every easing curve
    "${DIL_DIR}/runtime/dil_animation.cpp" # the animation elements' clock
    "${DIL_DIR}/runtime/dil_anim_group.cpp" # SequentialAnimation, ParallelAnimation
    "${DIL_DIR}/runtime/dil_anim_property.cpp" # NumberAnimation, ColorAnimation, RotationAnimation
    "${DIL_DIR}/runtime/dil_anim_action.cpp" # PauseAnimation, PropertyAction, ScriptAction
    "${DIL_DIR}/runtime/dil_anim_spring.cpp" # SpringAnimation
    "${DIL_DIR}/runtime/dil_anim_smoothed.cpp" # SmoothedAnimation
    "${DIL_DIR}/runtime/dil_behavior.cpp"  # a Behavior's animation tree
    "${DIL_DIR}/runtime/dil_anim_anchor.cpp"      # AnchorAnimation
    "${DIL_DIR}/runtime/dil_anim_parent.cpp"      # ParentAnimation
    "${DIL_DIR}/runtime/dil_view_transition.cpp"  # a positioner's add, move, populate
    "${DIL_DIR}/runtime/dil_model.cpp"            # models and what follows them
    "${DIL_DIR}/runtime/dil_loader.cpp"           # Loader
    "${DIL_DIR}/runtime/dil_created.cpp"          # handles and created instances
    "${DIL_DIR}/runtime/dil_signal.cpp"           # dil::Signal, component/global connections
    "${DIL_DIR}/runtime/dil_view.cpp"             # ListView
    "${DIL_DIR}/runtime/dil_pathview.cpp"         # PathView
    "${DIL_DIR}/runtime/dil_table.cpp"            # TableView and header views
    "${DIL_DIR}/runtime/dil_tree.cpp"             # trees, and TreeView's rows
    "${DIL_DIR}/runtime/dil_checkgroup.cpp"       # checkable controls, kept exclusive
    "${DIL_DIR}/runtime/dil_popup.cpp"            # what is drawn above the screen
    "${DIL_DIR}/runtime/dil_swipe.cpp"            # which row is swiped open
    "${DIL_DIR}/runtime/dil_nav.cpp"              # StackView, TabBar, SwipeView, SplitView
    "${DIL_DIR}/runtime/dil_navigator.cpp"        # a Navigator's back stack
    "${DIL_DIR}/runtime/dil_i18n.cpp"             # dTr/dTranslate catalogs, language switching
    "${DIL_DIR}/runtime/dil_builtins_collate.cpp" # localeCompare
    "${DIL_DIR}/runtime/dil_collate.cpp"          # ...the collation algorithm
    "${DIL_DIR}/runtime/dil_collate_root.cpp"     # ...and CLDR's root table
    "${DIL_DIR}/runtime/dil_normalize.cpp"        # normalize(): NFC and NFD (B3)
    "${DIL_DIR}/runtime/dil_locale_case.cpp"      # toLocaleUpperCase / toLocaleLowerCase (B3)
    "${DIL_DIR}/runtime/dil_dyntr.cpp"            # app-owned runtime string tables
    "${DIL_DIR}/runtime/dil_date.cpp"             # `date`, Date.*, Calendar.*, Dil.formatDate
    "${DIL_DIR}/runtime/dil_date_zone.cpp"        # ...named time zones (TZif, Windows' ICU)
    "${DIL_DIR}/runtime/dil_date_parse.cpp"       # ...Date.fromString
    "${DIL_DIR}/runtime/dil_date_relative.cpp"    # ...toRelative, formatDuration
    "${DIL_DIR}/runtime/dil_a11y.cpp"             # Accessible.* and the accessibility tree
    "${DIL_DIR}/runtime/dil_screen.cpp"           # Screen.*, Application.state, clipboard, URLs
    "${DIL_DIR}/runtime/dil_clipboard_rich.cpp"   # ...the clipboard beyond text
    "${DIL_DIR}/runtime/dil_clipboard_mime.cpp"   # ...its HTML and MIME types
    "${DIL_DIR}/runtime/dil_settings.cpp"         # `persist property` storage
    "${DIL_DIR}/runtime/dil_window.cpp"           # Window values, reads through an element
    "${DIL_DIR}/runtime/dil_app_window.cpp"       # the app's window shown and hidden from C++ (dil::tray)
    "${DIL_DIR}/runtime/dil_reflect.cpp"   # what each element holds, for the inspector
    "${DIL_DIR}/net/dil_net.cpp"           # dil::net: URLs, the pool, the completion queue
    "${DIL_DIR}/net/dil_net_client.cpp"    # ...the Client
    "${DIL_DIR}/net/dil_net_body.cpp"      # ...forms, multipart and the auth headers
    "${DIL_DIR}/net/dil_net_cookies.cpp"   # ...the cookie jar, the same one the phone has
    "${DIL_DIR}/net/dil_net_psl.cpp"       # ...and the public suffix list it consults
    "${DIL_DIR}/net/dil_net_cache.cpp"     # ...the HTTP cache, on disk
    "${DIL_DIR}/net/dil_net_proxyauth.cpp" # ...proxy credentials (WinHTTP answers the 407 here)
    "${DIL_DIR}/net/dil_net_ntlm.cpp"      # ...NTLM, which the phone answers itself
    "${DIL_DIR}/net/dil_net_h1.cpp"        # ...HTTP/1.1 over a stream, under WebSocket
    "${DIL_DIR}/net/dil_net_ws.cpp"        # ...WebSocket: the handle, the threads, the events
    "${DIL_DIR}/net/dil_ws_object.cpp"     # ...and WebSocket { }, the element
    "${DIL_DIR}/net/dil_net_status.cpp"    # ...reachability, and the panel's simulated answer
    "${DIL_DIR}/net/dil_net_digest.cpp"    # ...Digest authentication
    "${DIL_DIR}/net/dil_net_watchdog.cpp"  # ...the first-byte and stall timeouts
    "${DIL_DIR}/net/dil_net_udp.cpp"       # ...UDP datagrams
    "${DIL_DIR}/net/dil_net_image.cpp"     # ...web pictures for Image
    "${DIL_DIR}/net/dil_net_tcp.cpp"       # ...a client TCP stream
    "${DIL_DIR}/net/dil_net_sock.cpp"      # ...blocking sockets for a thread of its own
    "${DIL_DIR}/bt/dil_bt.cpp"             # dil::bt: UUIDs and names
    "${DIL_DIR}/bt/dil_bt_none.cpp"        # ...and no Bluetooth in the preview: "unsupported"
    "${DIL_DIR}/bt/dil_bt_link.cpp"        # ...the remembered-device loop (F14), builds anywhere
    "${DIL_DIR}/notify/dil_notify.cpp"     # dil::notify: logged and toasted here
    "${DIL_DIR}/notify/dil_notify_none.cpp"
    "${DIL_DIR}/notify/dil_system_toast_none.cpp"  # ...SystemToast is DIL's drawn toast
    "${DIL_DIR}/alarm/dil_alarm.cpp"       # dil::alarm: no alarm clock here, set() says so
    "${DIL_DIR}/alarm/dil_alarm_none.cpp"
    "${DIL_DIR}/work/dil_work.cpp"         # dil::work: tasks run in-process, nothing scheduled
    "${DIL_DIR}/work/dil_work_download.cpp"
    "${DIL_DIR}/work/dil_work_none.cpp"
    "${DIL_DIR}/push/dil_push.cpp"         # dil::push: no transport in the preview
    "${DIL_DIR}/push/dil_push_none.cpp"
    "${DIL_DIR}/net/dil_net_ifaddr.cpp"    # ...and the machine's interface addresses
    "${DIL_DIR}/net/dil_net_req.cpp"       # ...and the .req layer, under a compiled request
    "${DIL_DIR}/net/dil_net_req_map.cpp"   # ...with make_request(), the id-keyed way in
    "${DIL_DIR}/net/dil_net_req_json.cpp"  # ...and the mapping a `result json ...` walks
    "${DIL_DIR}/net/dil_net_req_dirs.cpp"  # ...and where {cache} and {files} point
    "${DIL_DIR}/json/dil_json.cpp"         # dil::json: the value, the parser, the printer
    "${DIL_DIR}/json/dil_json_net.cpp"     # ...and Response::json(), the bridge between them
    "${DIL_DIR}/json/dil_json_stream.cpp"  # ...streamed: Parser, Reader, ElementStream
    "${DIL_DIR}/json/dil_json_net_stream.cpp"  # ...and a request's body into an ElementStream
    "${DIL_DIR}/zip/dil_zip.cpp"           # dil::zip: a read-only ZIP reader (EPUB and friends)
    "${DIL_DIR}/zip/dil_zip_writer.cpp"    # dil::zip::Writer (backups)
    "${DIL_DIR}/xml/dil_xml.cpp"           # dil::xml: a pull parser a stream reader
    ${_doc_srcs}
    "${DIL_DIR}/runtime/dil_document_page.cpp"  # DocumentPage, the element built on it
    "${DIL_DIR}/runtime/dil_painted.cpp"   # PaintedItem/Painter, `native element`
    "${DIL_DIR}/runtime/dil_canvas.cpp"    # Canvas, the same Painter
    "${DIL_DIR}/runtime/dil_touch.cpp"     # MultiPointTouchArea
    "${DIL_DIR}/runtime/dil_grab.cpp"
    "${DIL_DIR}/runtime/dil_deflate.cpp"
    "${DIL_DIR}/runtime/dil_png_write.cpp"
    "${DIL_DIR}/runtime/dil_jpeg_write.cpp"
    "${DIL_DIR}/runtime/dil_qr.cpp"            # QR codes (encoder)
    "${DIL_DIR}/runtime/dil_wav.cpp"       # dil::wav
    "${DIL_DIR}/support/dil_desktop.cpp"
    "${DIL_DIR}/platform/dil_platform_desktop.cpp"   # dil::platform: directories, locale, share (W0)
    "${DIL_DIR}/platform/dil_i18n_host.cpp"          # ...the system's languages into dil::i18n
    "${DIL_DIR}/support/dil_desktop_pick.cpp"
    "${DIL_DIR}/support/dil_secret.cpp"    # dil::secret, DPAPI here
    "${DIL_DIR}/crypto/dil_crypto_util.cpp"      # dil::crypto
    "${DIL_DIR}/crypto/dil_crypto_sha256.cpp"
    "${DIL_DIR}/crypto/dil_crypto_sha1.cpp"
    "${DIL_DIR}/crypto/dil_crypto_md5.cpp"
    "${DIL_DIR}/crypto/dil_crypto_blake2b.cpp"
    "${DIL_DIR}/crypto/dil_crypto_argon2.cpp"
    "${DIL_DIR}/crypto/dil_crypto_aes.cpp"
    "${DIL_DIR}/color/dil_dynamic_color.cpp"   # dil::color: Material You's schemes
    "${DIL_DIR}/third_party/mcu/cam/cam.cc"    # ...on Google's Material Color Utilities core
    "${DIL_DIR}/third_party/mcu/cam/hct.cc"
    "${DIL_DIR}/third_party/mcu/cam/hct_solver.cc"
    "${DIL_DIR}/third_party/mcu/cam/viewing_conditions.cc"
    "${DIL_DIR}/third_party/mcu/contrast/contrast.cc"
    "${DIL_DIR}/third_party/mcu/dislike/dislike.cc"
    "${DIL_DIR}/third_party/mcu/quantize/lab.cc"
    "${DIL_DIR}/third_party/mcu/temperature/temperature_cache.cc"
    "${DIL_DIR}/third_party/mcu/utils/utils.cc"
    )
if(WIN32)
    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/render/dil_d3d11.cpp"         # ...and the other (Direct3D 11)
        "${DIL_DIR}/render/dil_font_dwrite.cpp"   # DirectWrite's glyphs (font::set_raster)
        "${DIL_DIR}/net/dil_net_ws_win32.cpp"     # ...over WinHTTP's own WebSocket
        "${DIL_DIR}/net/dil_net_ws_frame.cpp"     # ...whose close reason it cuts (utf8_prefix)
        "${DIL_DIR}/net/dil_net_win32.cpp"      # ...WinHTTP, so the preview fetches for real
        "${DIL_DIR}/net/dil_net_status_win32.cpp" # ...and the Network List Manager under status()
        "${DIL_DIR}/support/dil_desktop_win32.cpp"    # the window, GL context, key mapping
        "${DIL_DIR}/support/dil_win32_uia.cpp"        # ...and each window's UI Automation tree (Narrator)
        "${DIL_DIR}/support/dil_drop_win32.cpp"       # drags from other apps onto DropArea
        "${DIL_DIR}/platform/dil_clipboard_win32.cpp" # the clipboard's pictures and files
        "${DIL_DIR}/support/dil_win32_surface.cpp")   # a window's drawable: GL or D3D11 swap chain
elseif(APPLE)
    # The Mac host's Cocoa layer and what rides on it, as dil/CMakeLists.txt's Mac dil_support has: the window,
    # its input and the child windows (the shapes shared with Linux), CoreText faces, VoiceOver's tree (the view
    # answers it), the platform services (the Keychain under dil::secret), Metal, and the system libcurl.
    set(_mtl_dir "${CMAKE_BINARY_DIR}/gen/mtl")
    add_custom_command(
        OUTPUT  "${_mtl_dir}/dil_msl_builtins.h"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_mtl_dir}"
        COMMAND "${DILC_EXE}" --msl-builtins "${_mtl_dir}/dil_msl_builtins.h"
        DEPENDS "${DILC_EXE}"
        COMMENT "dilc --msl-builtins (preview)"
        VERBATIM)
    set_source_files_properties("${DIL_DIR}/render/dil_metal.mm" "${DIL_DIR}/render/dil_gradient.cpp"
                                "${DIL_DIR}/render/dil_layer_fx.cpp" "${DIL_DIR}/render/dil_box_shadow.cpp"
                                "${DIL_DIR}/render/dil_text_sdf.cpp" PROPERTIES
        OBJECT_DEPENDS "${_mtl_dir}/dil_msl_builtins.h")
    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/support/dil_dl.cpp"
        "${DIL_DIR}/support/dil_desktop_host.cpp"
        "${DIL_DIR}/support/dil_desktop_windows.cpp"
        "${DIL_DIR}/support/macos/dil_desktop_cocoa.mm"
        "${DIL_DIR}/support/apple/dil_fonts_apple.mm"
        "${DIL_DIR}/support/macos/dil_a11y_cocoa.mm"
        "${DIL_DIR}/platform/dil_platform_macos.mm"
        "${DIL_DIR}/platform/dil_clipboard_apple.mm"
        "${DIL_DIR}/render/dil_metal.mm"
        "${DIL_DIR}/net/dil_net_curl.cpp"          # libcurl from the shared cache (dlopen), for requests
        "${DIL_DIR}/net/dil_net_ws_curl.cpp"       # ...and WebSockets, over libcurl's TLS
        "${DIL_DIR}/net/dil_net_ws_stream.cpp"     # ...with DIL's own handshake
        "${DIL_DIR}/net/dil_net_ws_frame.cpp"      # ...and framing
        "${DIL_DIR}/net/dil_net_status_apple.mm")  # ...NWPathMonitor for reachability
    target_include_directories(dil_runtime PRIVATE "${_mtl_dir}")
else()
    # The Linux host's display layer and what rides on it, as dil/CMakeLists.txt's Linux dil_support has.
    set(_wl_dir "${CMAKE_BINARY_DIR}/gen/wl")
    file(GLOB _wl_xmls "${DIL_DIR}/third_party/wayland-protocols/*.xml")
    list(SORT _wl_xmls)
    set(_wl_srcs "")
    foreach(_x IN LISTS _wl_xmls)
        get_filename_component(_n "${_x}" NAME_WE)
        string(REPLACE "-" "_" _n "${_n}")
        list(APPEND _wl_srcs "${_wl_dir}/dil_wl_${_n}.cpp")
    endforeach()
    find_program(_dil_python NAMES python3 python REQUIRED)
    add_custom_command(
        OUTPUT  ${_wl_srcs} "${_wl_dir}/dil_wl_protocols.h"
        COMMAND "${_dil_python}" "${DIL_DIR}/tools/linux/wl_scan.py" "${_wl_dir}" ${_wl_xmls}
        DEPENDS ${_wl_xmls} "${DIL_DIR}/tools/linux/wl_scan.py"
        COMMENT "wayland protocol bindings (preview)"
        VERBATIM)
    target_sources(dil_runtime PRIVATE
        ${_wl_srcs}
        "${DIL_DIR}/net/dil_net_desktop.cpp"       # no network backend of its own yet: "unsupported"
        "${DIL_DIR}/net/dil_net_ws_none.cpp"
        "${DIL_DIR}/support/dil_dl.cpp"
        "${DIL_DIR}/support/dil_dbus.cpp"
        "${DIL_DIR}/support/linux/dil_wl.cpp"
        "${DIL_DIR}/support/linux/dil_desktop_linux.cpp"
        "${DIL_DIR}/support/linux/dil_desktop_display.cpp"
        "${DIL_DIR}/support/linux/dil_desktop_wayland.cpp"
        "${DIL_DIR}/support/linux/dil_desktop_x11.cpp"
        "${DIL_DIR}/support/linux/dil_egl.cpp"
        "${DIL_DIR}/support/dil_desktop_windows.cpp"
        "${DIL_DIR}/support/dil_desktop_host.cpp"
        "${DIL_DIR}/support/linux/dil_fonts_linux.cpp"
        "${DIL_DIR}/platform/dil_platform_linux.cpp"
        "${DIL_DIR}/platform/dil_clipboard_linux.cpp")
    target_include_directories(dil_runtime PRIVATE "${_wl_dir}")
endif()

if(WIN32)
# Direct3D 11's shaders: dil/render/dil_d3d11.hlsl through fxc, one header per
# entry point (the same list dil/CMakeLists.txt's _dil_d3d11_shaders() builds).
set(_d3d11_dir "${CMAKE_BINARY_DIR}/gen/d3d11")
file(MAKE_DIRECTORY "${_d3d11_dir}")
set(_hlsl "${DIL_DIR}/render/dil_d3d11.hlsl")
set(_d3d11_outs "")
foreach(_e "vs_main:vs_4_0:kVsMain" "ps_main:ps_4_0:kPsMain" "ps_blur:ps_4_0:kPsBlur"
           "ps_shadow:ps_4_0:kPsShadow"
           # The graphics work's shader variants: included only by the feature's own .cpp.
           "ps_gradient:ps_4_0:kPsGradient" "ps_roundclip:ps_4_0:kPsRoundClip" "ps_blendshader:ps_4_0:kPsBlendShader"
                   "ps_colormatrix:ps_4_0:kPsColorMatrix" "ps_opacitymask:ps_4_0:kPsOpacityMask"
                   "ps_innershadow:ps_4_0:kPsInnerShadow" "ps_pattern:ps_4_0:kPsPattern"
                   "ps_boxshadow:ps_4_0:kPsBoxShadow" "ps_sdftext:ps_4_0:kPsSdfText"
                   "ps_lcdtext:ps_4_0:kPsLcdText")
    string(REPLACE ":" ";" _p "${_e}")
    list(GET _p 0 _entry)
    list(GET _p 1 _profile)
    list(GET _p 2 _var)
    add_custom_command(
        OUTPUT  "${_d3d11_dir}/${_var}.h"
        COMMAND "${DIL_FXC}" /nologo /T ${_profile} /E ${_entry} /O3 /Vn ${_var} /Fh "${_d3d11_dir}/${_var}.h" "${_hlsl}"
        DEPENDS "${_hlsl}"
        COMMENT "fxc ${_entry}"
        VERBATIM)
    list(APPEND _d3d11_outs "${_d3d11_dir}/${_var}.h")
endforeach()
set_source_files_properties("${DIL_DIR}/render/dil_d3d11.cpp" "${DIL_DIR}/render/dil_gradient.cpp"
                            "${DIL_DIR}/render/dil_layer_fx.cpp" "${DIL_DIR}/render/dil_box_shadow.cpp"
                            "${DIL_DIR}/render/dil_text_sdf.cpp" "${DIL_DIR}/render/dil_font_dwrite.cpp"
                            PROPERTIES OBJECT_DEPENDS "${_d3d11_outs}")
endif()

# dil::sql, when the app asked for it: one copy, here, for the exe and every
# reloaded screen to share (see the top of this file). SQLite is its own object
# library so its own flags -- the shipping -D list, no warnings -- do not have to
# be told apart from the runtime's per source file.
if(DIL_SQL)
    include("${DIL_DIR}/sql/dil_sql.cmake")
    if(DIL_SQLITE_SYSTEM)
        # Android 9's SQLite for an app on the phone's own (dil_add_preview() handed
        # its directory over as DIL_SQLITE_DIR), and the SQL the runtime writes
        # held to it.
        get_filename_component(_sqlite_dir "${DIL_SQLITE_DIR}" ABSOLUTE)
        dil_fetch_sqlite_android("${_sqlite_dir}")
        dil_sqlite_defines(_sqlite_defs ANDROID)
        target_compile_definitions(dil_runtime PUBLIC DIL_SQL_322=1)
    else()
        dil_sqlite_dir(_sqlite_dir)
        dil_sqlite_defines(_sqlite_defs)
    endif()

    add_library(dil_sqlite3 OBJECT "${_sqlite_dir}/sqlite3.c")
    target_compile_definitions(dil_sqlite3 PRIVATE ${_sqlite_defs})
    if(MSVC)
        target_compile_options(dil_sqlite3 PRIVATE /w)
    else()
        target_compile_options(dil_sqlite3 PRIVATE -w)
    endif()

    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/sql/dil_sql.cpp"           # dil::sql: the wrapper over SQLite
        "${DIL_DIR}/sql/dil_sql_qry.cpp"       # dil::sql::qry: the runtime under a compiled .qry
        "${DIL_DIR}/sql/dil_sql_qry_async.cpp" # ...its per-thread connections and the database worker
        "${DIL_DIR}/runtime/dil_query.cpp"     # ...and the DIL `Query` element over it
        $<TARGET_OBJECTS:dil_sqlite3>)
    target_include_directories(dil_runtime PUBLIC "${_sqlite_dir}")
endif()

# The opt-in text features the app asked for (dil/cmake/dil_text.cmake): the
# preview shows what the device will, so it links the same ones.
include("${DIL_DIR}/cmake/dil_text.cmake")
dil_text_sources("${DIL_DIR}" _text_srcs _text_support _text_defs _text_inc)
target_sources(dil_runtime PRIVATE ${_text_srcs} ${_text_support})
if(_text_defs)
    target_compile_definitions(dil_runtime PRIVATE ${_text_defs})
endif()
if(_text_inc)
    target_include_directories(dil_runtime PRIVATE ${_text_inc})
endif()

# The picture formats the app asked for (IMAGE_WEBP, IMAGE_AVIF, IMAGE_HEIC):
# the preview shows what the device will -- HEIC through WIC here, as the
# Windows app does.
dil_image_formats_sources("${DIL_DIR}" _imgf_srcs _imgf_defs _imgf_libs)
if(_imgf_srcs)
    target_sources(dil_runtime PRIVATE ${_imgf_srcs})
    target_compile_definitions(dil_runtime PRIVATE ${_imgf_defs})
    target_link_libraries(dil_runtime PRIVATE ${_imgf_libs})
endif()

# dil::audio, when the app said AUDIO: the preview plays what the device will,
# through WASAPI (CoreAudio on a Mac, PipeWire/Pulse/ALSA on Linux).
include("${DIL_DIR}/cmake/dil_audio.cmake")
dil_audio_sources("${DIL_DIR}" _audio_srcs _audio_defs _audio_libs)
if(_audio_srcs)
    target_sources(dil_runtime PRIVATE ${_audio_srcs})
    target_compile_definitions(dil_runtime PUBLIC ${_audio_defs})
    target_link_libraries(dil_runtime PRIVATE ${_audio_libs})
endif()

# Links and shares (LINKS / SHARE_IN): the listeners and the Inbound element;
# no host start -- the preview's own --link and --share-* deliver instead.
if(DIL_INBOUND)
    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/platform/dil_inbound.cpp"
        "${DIL_DIR}/platform/dil_inbound_object.cpp")
    target_compile_definitions(dil_runtime PUBLIC DIL_INBOUND=1)
endif()

# PROCESS: dil::process and Process { }, as the app has them.
if(DIL_PROCESS)
    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/process/dil_process.cpp"
        "${DIL_DIR}/process/dil_process_object.cpp")
endif()

# KEEP_ALIVE: nothing to keep alive on a desktop; the stub says so.
if(DIL_KEEPALIVE)
    target_sources(dil_runtime PRIVATE "${DIL_DIR}/keepalive/dil_keepalive_none.cpp")
endif()

# SYSTEM_TRAY: the tray icon, for real -- the preview is a Windows program too.
if(DIL_TRAY)
    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/tray/dil_tray.cpp"
        "${DIL_DIR}/tray/dil_tray_object.cpp"
        "${DIL_DIR}/tray/dil_tray_win32.cpp")
endif()

# AUTOSTART, SYSTEM_VOLUME, SYSTEM_STATS, NOW_PLAYING: the Windows backends,
# for real -- the preview is a Windows program (dil_desktop_system.cmake).
include("${DIL_DIR}/cmake/dil_desktop_system.cmake")
dil_desktop_system_sources("${DIL_DIR}" _dsys_srcs _dsys_libs)
if(_dsys_srcs)
    target_sources(dil_runtime PRIVATE ${_dsys_srcs})
endif()

# MEDIA_LIBRARY: dil::media over a folder of pictures ($DIL_MEDIA_ROOT, else
# the user's Pictures), as a desktop build of the app has it.
if(DIL_MEDIA)
    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/media/dil_media.cpp"
        "${DIL_DIR}/media/dil_media_desktop.cpp")
endif()

# ACCESSIBILITY: the preview's windows answer the platform's screen reader, as
# the app's do; without it the bridge is compiled but never called.
if(DIL_ACCESSIBILITY)
    target_compile_definitions(dil_runtime PUBLIC DIL_ACCESSIBILITY=1)
endif()

# dil::dyn, when the app said DYNAMIC: the builder, the store, Host, the
# signature check and fetch(), and the primitives' table dilc writes.
if(DIL_DYNAMIC)
    add_custom_command(
        OUTPUT  "${CMAKE_BINARY_DIR}/dyn/dil_dyn_primitives.cpp"
        COMMAND "${DILC_EXE}" --dyn-primitives "${CMAKE_BINARY_DIR}/dyn/dil_dyn_primitives.cpp"
        DEPENDS "${DILC_EXE}"
        COMMENT "dilc --dyn-primitives"
        VERBATIM)
    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/dyn/dil_dyn.cpp"
        "${DIL_DIR}/dyn/dil_dyn_doc.cpp"
        "${DIL_DIR}/dyn/dil_dyn_sign.cpp"
        "${DIL_DIR}/dyn/dil_dyn_net.cpp"
        "${CMAKE_BINARY_DIR}/dyn/dil_dyn_primitives.cpp")
    target_compile_definitions(dil_runtime PUBLIC DIL_DYNAMIC=1)
endif()

# The regular-expression parser and interpreter, when the app said REGEX: what
# RegExp() over a pattern made while running needs. dilc was told (--regex).
if(DIL_REGEX)
    target_sources(dil_runtime PRIVATE
        "${DIL_DIR}/runtime/dil_regex_parse.cpp"
        "${DIL_DIR}/runtime/dil_regex_run.cpp")
    if(DIL_REGEX_UNICODE)
        target_sources(dil_runtime PRIVATE "${DIL_DIR}/runtime/dil_regex_props.cpp")
    endif()
endif()

# PDFium, when the app asked for it: one copy of pdfium.dll.lib linked into
# dil_runtime.dll (see dil::sql's comment just above -- same reasoning), and
# pdfium.dll itself copied beside dil-preview.exe once dil_runtime is built,
# since that is the directory Windows searches for a DLL's own dependencies.
if(DIL_PDFIUM AND APPLE)
    # libpdfium.dylib by @rpath: the rpath is where it was fetched to, since nothing is bundled here.
    include("${DIL_DIR}/pdfium/dil_pdfium.cmake")
    dil_add_pdfium_macos(dil_runtime _pdfium_dylib)
    get_filename_component(_pdfium_lib_dir "${_pdfium_dylib}" DIRECTORY)
    set_property(TARGET dil_runtime APPEND PROPERTY BUILD_RPATH "${_pdfium_lib_dir}")
    target_include_directories(dil_runtime PUBLIC "$<TARGET_PROPERTY:pdfium,INTERFACE_INCLUDE_DIRECTORIES>")
elseif(DIL_PDFIUM AND NOT WIN32)
    include("${DIL_DIR}/pdfium/dil_pdfium.cmake")
    dil_add_pdfium_linux(dil_runtime _pdfium_so)
    target_include_directories(dil_runtime PUBLIC "$<TARGET_PROPERTY:pdfium,INTERFACE_INCLUDE_DIRECTORIES>")
elseif(DIL_PDFIUM)
    include("${DIL_DIR}/pdfium/dil_pdfium.cmake")
    dil_add_pdfium_preview(dil_runtime _pdfium_dll)

    add_custom_command(TARGET dil_runtime POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${_pdfium_dll}" "$<TARGET_FILE_DIR:dil_runtime>/pdfium.dll"
        COMMENT "dil-preview: copying pdfium.dll"
        VERBATIM)
endif()

set_target_properties(dil_runtime PROPERTIES
    WINDOWS_EXPORT_ALL_SYMBOLS ON
    RUNTIME_OUTPUT_DIRECTORY "${DIL_PREVIEW_OUTPUT_DIR}$<0:>")

target_include_directories(dil_runtime PUBLIC
    "${DIL_REPO_ROOT}")          # so anything can say #include "dil/..."

target_compile_definitions(dil_runtime PUBLIC ${DIL_PREVIEW_DEFS})
target_compile_options(dil_runtime PRIVATE ${DIL_PREVIEW_WARNINGS})
target_compile_definitions(dil_runtime PRIVATE _CRT_SECURE_NO_WARNINGS)   # as dil_windows.cmake's
if(MSVC)
    # Third-party code, left as shipped.
    set_source_files_properties("${DIL_DIR}/third_party/mcu/temperature/temperature_cache.cc"
        PROPERTIES COMPILE_OPTIONS /wd4267)
endif()
if(WIN32)
    target_link_libraries(dil_runtime PUBLIC opengl32 ws2_32 iphlpapi d3d11 dxgi)
    target_include_directories(dil_runtime PRIVATE "${_d3d11_dir}")
elseif(APPLE)
    # The frameworks the Cocoa layer speaks to (dil/cmake/dil_macos.cmake's list), private to the runtime: the
    # reload unit links nothing of Cocoa. GL is dlsym'd from the OpenGL framework, libcurl dlopen'd.
    find_package(Threads REQUIRED)
    target_link_libraries(dil_runtime PUBLIC Threads::Threads)
    target_link_libraries(dil_runtime PRIVATE
        "-framework Cocoa" "-framework QuartzCore" "-framework Metal" "-framework CoreVideo" "-framework IOKit"
        "-framework Carbon" "-framework Security" "-framework CoreText" "-framework CoreGraphics"
        "-framework Network" "-framework AVFoundation" "-framework CoreMedia" "-framework CoreBluetooth"
        "-framework UniformTypeIdentifiers")
    target_compile_options(dil_runtime PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    set_target_properties(dil_runtime PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${DIL_PREVIEW_OUTPUT_DIR}")
else()
    # Everything graphical is dlopen()ed (dil/support/dil_dl.h).
    find_package(Threads REQUIRED)
    target_link_libraries(dil_runtime PUBLIC Threads::Threads pthread dl m rt)
    # Beside dil-preview: libdil_runtime.so is found through $ORIGIN, from the exe and from ui_reload.so's
    # directory one level down.
    set_target_properties(dil_runtime PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${DIL_PREVIEW_OUTPUT_DIR}")
endif()

# ---------------------------------------------------------------------------
# dil-preview.exe
# ---------------------------------------------------------------------------

add_executable(dil-preview
    dil_preview.cpp
    layout_editor.cpp   # --edit-layout; stubs without DYNAMIC
    ${_generated}
    ${_req_generated}
    ${_qry_generated}
    ${_nav_generated}
    ${DIL_HARNESS_FILES}
    "${_gen}/dil_ui_registry.cpp"
    ${_icons_generated}
    ${DIL_FONTS_TABLE}
    ${_panel_generated})

set_target_properties(dil-preview PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${DIL_PREVIEW_OUTPUT_DIR}$<0:>")

# ${_gen} for the generated headers, ${_panel_gen} for the panel's own copy;
# CMAKE_CURRENT_SOURCE_DIR for panel.dil's own panel_bridge.h;
# DIL_EXTRA_INCLUDES for whatever a `native { #include ... }` block in a
# previewed screen reaches for.
target_include_directories(dil-preview PRIVATE
    "${_gen}" "${_panel_gen}" "${CMAKE_CURRENT_SOURCE_DIR}" ${DIL_EXTRA_INCLUDES})

if(NOT DIL_FONT_DIR)
    get_filename_component(DIL_FONT_DIR "${DIL_FONT_FILE}" DIRECTORY)
endif()
if(NOT DIL_PREVIEW_SOURCE_ROOT)
    set(DIL_PREVIEW_SOURCE_ROOT "${DIL_REPO_ROOT}")
endif()

# Forward slashes all the way through: Windows file APIs, PowerShell and adb all
# take them, and nothing then has to survive being escaped twice on the way into
# a string literal.

# What a reload needs: the CMake that configured this project, this build
# directory, and the files whose saving should start one. A multi-config
# generator needs the config named too.
string(REPLACE ";" "|" _watch_arg "${DIL_WATCH_FILES}")

# The directory of each .dil, which is what an Image's source is relative to.
set(_asset_roots "")
foreach(_dil IN LISTS DIL_UI_FILES)
    get_filename_component(_d "${_dil}" DIRECTORY)
    if(NOT _d IN_LIST _asset_roots)
        list(APPEND _asset_roots "${_d}")
    endif()
endforeach()
string(REPLACE ";" "|" _assets_arg "${_asset_roots}")

target_compile_definitions(dil-preview PRIVATE
    DIL_PREVIEW_NS=${DIL_NAMESPACE}
    DIL_PREVIEW_DEFAULT_FONT="${DIL_FONT_FILE}"
    DIL_PREVIEW_FONT_DIR="${DIL_FONT_DIR}"
    DIL_PREVIEW_ROOT="${DIL_PREVIEW_SOURCE_ROOT}"
    DIL_PREVIEW_CMAKE="${CMAKE_COMMAND}"
    DIL_PREVIEW_BUILD_DIR="${CMAKE_BINARY_DIR}"
    DIL_PREVIEW_RELOAD_DLL="${DIL_PREVIEW_OUTPUT_DIR}/reload/${CMAKE_SHARED_LIBRARY_PREFIX}ui_reload${CMAKE_SHARED_LIBRARY_SUFFIX}"
    DIL_PREVIEW_WATCH="${_watch_arg}"
    DIL_PREVIEW_ASSETS="${_assets_arg}"
    _CRT_SECURE_NO_WARNINGS)   # fopen/getenv/system, used deliberately

target_compile_options(dil-preview PRIVATE ${DIL_PREVIEW_WARNINGS})
target_link_libraries(dil-preview PRIVATE dil_runtime)
if(DIL_EXTERNAL_LIBS)
    target_link_libraries(dil-preview PRIVATE ${DIL_EXTERNAL_LIBS})
endif()
if(APPLE)
    # The screen's size, to fit the window to (CGDisplayBounds).
    target_link_libraries(dil-preview PRIVATE "-framework CoreGraphics")
    # An executable exports its symbols on the Mac, and dyld binds a weak definition -- an inline function, a
    # vtable -- to the first image that has one: ui_reload.NNN.dylib's own copies of the generated screens' would
    # be bound to the ones this executable was built with, and a reload would run the old code. So it exports
    # nothing -- nothing links against it -- and the reload unit's are its own, as a DLL's are on Windows.
    target_link_options(dil-preview PRIVATE "LINKER:-no_exported_symbols")
endif()
if(DIL_APP_DEFINES)
    target_compile_definitions(dil-preview PRIVATE ${DIL_APP_DEFINES})
endif()

# ---------------------------------------------------------------------------
# ui_reload.dll - the screens, rebuilt while the preview runs
# ---------------------------------------------------------------------------
#
# The same sources as the exe, as a DLL, and out of ALL: it is built by the
# running preview, not by whoever builds the preview. Because it is a target of
# this already-configured project, a reload is one command that regenerates
# through dilc, compiles and links, with the toolchain environment already set
# up -- and reports errors exactly as a normal build does.
#
# The preview copies the result aside before loading it, so this file is free to
# be rewritten while an earlier version is still in memory.

add_library(ui_reload SHARED EXCLUDE_FROM_ALL
    reload_entry.cpp
    ${_generated}
    ${_req_generated}
    ${_qry_generated}
    ${_nav_generated}
    ${DIL_HARNESS_FILES}
    "${_gen}/dil_ui_registry.cpp")

set_target_properties(ui_reload PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${DIL_PREVIEW_OUTPUT_DIR}/reload$<0:>"
    LIBRARY_OUTPUT_DIRECTORY "${DIL_PREVIEW_OUTPUT_DIR}/reload$<0:>"
    ARCHIVE_OUTPUT_DIRECTORY "${DIL_PREVIEW_OUTPUT_DIR}/reload$<0:>")

target_include_directories(ui_reload PRIVATE "${_gen}" ${DIL_EXTRA_INCLUDES})

target_compile_definitions(ui_reload PRIVATE
    DIL_PREVIEW_NS=${DIL_NAMESPACE}
    _CRT_SECURE_NO_WARNINGS)

target_compile_options(ui_reload PRIVATE ${DIL_PREVIEW_WARNINGS})
# The Mac: a reload is the time one screen's generated C++ takes to compile, and a large one (demo's
# main_screen.dil.cpp, 2 MB) takes a minute optimised against a quarter of that without. The runtime the
# screens call into stays optimised in dil_runtime, and the exe's own copy of the screens too.
if(APPLE)
    target_compile_options(ui_reload PRIVATE -O0)
endif()
target_link_libraries(ui_reload PRIVATE dil_runtime)
if(DIL_EXTERNAL_LIBS)
    target_link_libraries(ui_reload PRIVATE ${DIL_EXTERNAL_LIBS})
endif()
if(DIL_APP_DEFINES)
    target_compile_definitions(ui_reload PRIVATE ${DIL_APP_DEFINES})
endif()

# Linux: the reload unit must be one dlclose() can let go (dil/tools/linux/check-reload-unit.sh says why). The Mac:
# dyld never unloads an image with Objective-C in it, so the reload unit must hold none
# (dil/tools/macos/check-reload-unit.sh).
if(APPLE)
    add_custom_command(TARGET ui_reload POST_BUILD
        COMMAND "${DIL_DIR}/tools/macos/check-reload-unit.sh" "$<TARGET_FILE:ui_reload>"
        VERBATIM)
elseif(NOT WIN32)
    add_custom_command(TARGET ui_reload POST_BUILD
        COMMAND "${DIL_DIR}/tools/linux/check-reload-unit.sh" "$<TARGET_FILE:ui_reload>"
        VERBATIM)
endif()
