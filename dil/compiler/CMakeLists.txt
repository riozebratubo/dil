#
# dilc - the DIL compiler. This is a HOST tool: it runs on the build machine
# and ships nothing to the device, so unlike dil/runtime it is built with the
# full standard library and exceptions enabled.
#
cmake_minimum_required(VERSION 3.16)
# C as well as C++: the .qry front end links the SQLite amalgamation, which is C.
project(dilc C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Everything but main() is a library: dilc and the converter (dil/convert)
# are two programs over the same lexer, parser, sema and loader. dilc's own
# behaviour is exactly what it was.
add_library(dilc_core STATIC
    dil_lexer.cpp
    dil_parser.cpp
    dil_sema.cpp
    dil_emit.cpp
    # A component that is another component, merged before sema sees it.
    dil_dump_load.cpp
    dil_inherit.cpp
    # The file loader: imports, the controls a style ships, `Name : Base`.
    dil_loader.cpp
    # The thread the compiler runs on: a stack deep enough for its recursion.
    dil_stack.cpp
    # --pack-assets and --png-to-ico, for the Windows build.
    dil_pack.cpp
    # ShaderEffect GLSL -> HLSL for the Windows build.
    dil_hlsl.cpp
    # The GLSL subset front end both emitters stand on.
    dil_glsl_subset.cpp
    dil_spirv.cpp
    # ShaderEffect GLSL -> Metal Shading Language for the macOS build.
    dil_msl.cpp
    # DIL's own shaders, emitted as SPIR-V for the Vulkan backend (--spirv-builtins)
    # and as MSL for the Metal backend (--msl-builtins).
    dil_builtin_shaders.cpp
    # dilc --lsp: the language server editors talk to (zed/).
    dil_lsp.cpp
    # dilc --format, which the language server formats with too.
    dil_format.cpp
    # dilc --lint, the rules over a checked file.
    dil_lint.cpp
    # SVG, compiled to the static data a vector icon is (dil_vicon.h).
    dil_svg.cpp
    # --subset-font: a FONTS font marked GLYPHS, cut to what the sources write.
    dil_font_subset.cpp
    # The second front end: .req, the requests an app declares. It shares the
    # lexer and nothing else -- its own parser, sema and emitter, and a flat
    # AST, which is what keeps a second grammar in one compiler affordable.
    dil_req_parser.cpp
    dil_req_sema.cpp
    dil_req_emit.cpp
    # The third front end: .qry, the queries an app runs over dil::sql. Its check
    # pass builds each Database's schema in SQLite and prepares every query
    # against it, so dilc links SQLite too (dilc_sqlite3, below).
    dil_qry_parser.cpp
    dil_qry_expr.cpp
    dil_qry_sema.cpp
    dil_qry_check.cpp
    dil_qry_map.cpp
    dil_qry_emit.cpp
    # The fourth front end: .nav, the routes an app declares.
    # Lowered to a global and to the Navigator's dispatch, both .dil text the
    # parser above reads: no sema or emitter of its own.
    dil_nav_front.cpp
    dil_nav_lower.cpp
    # The same decoder the phone and the preview use: a picture dilc embeds and
    # one the device reads at run time have to come out identical.
    ../runtime/dil_png.cpp
    ../runtime/dil_inflate.cpp
    ../runtime/dil_jpeg.cpp
    ../runtime/dil_gif.cpp
    # WebP's and HEIF's (AVIF, HEIC) headers, for a packed picture's size.
    # dilc decodes neither: like a JPEG, such a picture travels as it is.
    ../runtime/dil_webp.cpp
    ../runtime/dil_heif.cpp
    # The PNG encoder, for --png-to-icons (the Linux build's hicolor sizes).
    ../runtime/dil_png_write.cpp
    ../runtime/dil_jpeg_write.cpp
    ../runtime/dil_deflate.cpp
    # The same rich-text parser, for the same reason: markup written as a
    # literal is parsed here, one built while running is parsed there.
    ../runtime/dil_rich_parse.cpp
    # ...and Markdown into it, for a Text.MarkdownText literal.
    ../runtime/dil_rich_md.cpp
    # The same regular-expression parser: a literal pattern is parsed here and
    # written out as a C++ matcher, one built while running is parsed there.
    dil_regex_cxx.cpp
    # --debug-lines: markers into #line, and the .dilmap's JSON.
    dil_debug_lines.cpp
    ../runtime/dil_regex_parse.cpp
    ../runtime/dil_regex_props.cpp
    ../runtime/dil_unicode.cpp)

# SQLite, for the .qry front end: the same amalgamation the device links, built
# with the same -D list (dil/sql/sqlite_defines.txt), so what dilc refuses is what
# the phone would refuse. Fetched into dil/third_party/sqlite at configure time if
# it is not there (dil/sql/fetch_sqlite.cmake); DILC_SQLITE_DIR names a copy of
# your own.
include("${CMAKE_CURRENT_LIST_DIR}/../sql/fetch_sqlite.cmake")
get_filename_component(_dilc_sqlite_default "${CMAKE_CURRENT_LIST_DIR}/../third_party/sqlite" ABSOLUTE)
set(DILC_SQLITE_DIR "${_dilc_sqlite_default}" CACHE PATH
    "Directory holding sqlite3.c and sqlite3.h for dilc's .qry check (fetched into if absent)")
dil_fetch_sqlite("${DILC_SQLITE_DIR}")

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../sql/sqlite_defines.txt" _dilc_sqlite_lines)
set(_dilc_sqlite_defs "")
foreach(_line IN LISTS _dilc_sqlite_lines)
    string(REGEX REPLACE "#.*$" "" _line "${_line}")
    string(STRIP "${_line}" _line)
    if(_line)
        list(APPEND _dilc_sqlite_defs "${_line}")
    endif()
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_LIST_DIR}/../sql/sqlite_defines.txt")

# One difference from the device's list, and only for the API: dilc asks each
# result column where it came from (sqlite3_column_origin_name), which needs
# SQLITE_ENABLE_COLUMN_METADATA and so cannot have SQLITE_OMIT_DECLTYPE. Neither
# touches the SQL grammar, so what dilc refuses is still what the phone refuses.
list(REMOVE_ITEM _dilc_sqlite_defs SQLITE_OMIT_DECLTYPE)
list(APPEND _dilc_sqlite_defs SQLITE_ENABLE_COLUMN_METADATA)

add_library(dilc_sqlite3 STATIC "${DILC_SQLITE_DIR}/sqlite3.c")
target_compile_definitions(dilc_sqlite3 PRIVATE ${_dilc_sqlite_defs})
target_include_directories(dilc_sqlite3 PUBLIC "${DILC_SQLITE_DIR}")
if(MSVC)
    # /W0, not /w: under the Visual Studio generator /W0 replaces the project's
    # warning level, while /w was added next to MSBuild's /W1 (cl D9025).
    target_compile_options(dilc_sqlite3 PRIVATE /W0)
else()
    target_compile_options(dilc_sqlite3 PRIVATE -w)
endif()

# The second SQLite: 3.22.0, what Android 9 ships, for the .qry
# check of an app built `SQLITE system` (dilc --sqlite android). Built with
# Android's own -D list (dil/sql/sqlite322_defines.txt) plus the same column
# metadata the check asks the bundled one for, and with every name it exports
# renamed -- read here off the amalgamation's own `SQLITE_API` lines into
# dilc_sqlite322_rename.h -- so that it and dilc_sqlite3 link side by side.
# dilc_sqlite_api.h says how the check reaches either.
get_filename_component(_dilc_sqlite322_default "${CMAKE_CURRENT_LIST_DIR}/../third_party/sqlite-3.22.0" ABSOLUTE)
set(DILC_SQLITE322_DIR "${_dilc_sqlite322_default}" CACHE PATH
    "Directory holding SQLite 3.22.0's sqlite3.c and sqlite3.h, Android 9's (fetched into if absent)")
dil_fetch_sqlite_android("${DILC_SQLITE322_DIR}")

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/../sql/sqlite322_defines.txt" _dilc_sqlite322_lines)
set(_dilc_sqlite322_defs "")
foreach(_line IN LISTS _dilc_sqlite322_lines)
    string(REGEX REPLACE "#.*$" "" _line "${_line}")
    string(STRIP "${_line}" _line)
    if(_line)
        list(APPEND _dilc_sqlite322_defs "${_line}")
    endif()
endforeach()
list(APPEND _dilc_sqlite322_defs SQLITE_ENABLE_COLUMN_METADATA)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_LIST_DIR}/../sql/sqlite322_defines.txt")

set(_dilc_rename "${CMAKE_CURRENT_BINARY_DIR}/sqlite322/dilc_sqlite322_rename.h")
# A replaced amalgamation must re-run this configure step, or new exported
# names stay unprefixed and collide with dilc_sqlite3 at link.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${DILC_SQLITE322_DIR}/sqlite3.c")
if(NOT EXISTS "${_dilc_rename}" OR "${DILC_SQLITE322_DIR}/sqlite3.c" IS_NEWER_THAN "${_dilc_rename}")
    file(STRINGS "${DILC_SQLITE322_DIR}/sqlite3.c" _api_lines REGEX "^SQLITE_API ")
    set(_names "")
    foreach(_line IN LISTS _api_lines)
        if(_line MATCHES "(sqlite3[A-Za-z0-9_]*) *[(;=[]")
            list(APPEND _names "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _names)
    list(SORT _names)
    set(_text "/* Written by dil/compiler/CMakeLists.txt from SQLite 3.22.0's SQLITE_API lines: every\n")
    string(APPEND _text " * name the amalgamation exports, given dilc's own prefix (dilc_sqlite_322.c). */\n")
    string(APPEND _text "#pragma once\n")
    foreach(_n IN LISTS _names)
        string(APPEND _text "#define ${_n} dilc322_${_n}\n")
    endforeach()
    file(WRITE "${_dilc_rename}" "${_text}")
endif()

add_library(dilc_sqlite322 STATIC dilc_sqlite_322.c)
target_compile_definitions(dilc_sqlite322 PRIVATE ${_dilc_sqlite322_defs})
# Its own include path only: "sqlite3.c" must be 3.22's, never the bundled copy
# dilc_sqlite3 puts on dilc_core's path.
target_include_directories(dilc_sqlite322 PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/sqlite322"
                                                  "${DILC_SQLITE322_DIR}" "${CMAKE_CURRENT_LIST_DIR}")
if(MSVC)
    target_compile_options(dilc_sqlite322 PRIVATE /W0)
else()
    target_compile_options(dilc_sqlite322 PRIVATE -w)
endif()

target_sources(dilc_core PRIVATE dilc_sqlite_bundled.c)

find_package(Threads REQUIRED)
target_link_libraries(dilc_core PUBLIC dilc_sqlite3 dilc_sqlite322 Threads::Threads)

add_executable(dilc dil_main.cpp)
target_link_libraries(dilc PRIVATE dilc_core)

# Where dil/controls/*.dil live, for a dilc run that was not told. An absolute
# path baked into a build tool that never leaves this machine; --controls
# overrides it.
target_compile_definitions(dilc_core PRIVATE
    DILC_CONTROLS_DIR="${CMAKE_CURRENT_LIST_DIR}/../controls")

# So dil_sema.cpp can say #include "dil/runtime/dil_png.h".
target_include_directories(dilc_core PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../.." "${CMAKE_CURRENT_LIST_DIR}")

if(MSVC)
    target_compile_options(dilc_core PUBLIC /W4 /permissive- /EHsc /utf-8)
    # A UTF-8 process code page (dilc.manifest): paths with any characters in
    # them, in argv and in what dilc prints.
    target_sources(dilc PRIVATE "${CMAKE_CURRENT_LIST_DIR}/dilc.manifest")
else()
    target_compile_options(dilc_core PUBLIC -Wall -Wextra)
endif()

# The converter under dil/convert. Off by default: an app build
# builds dilc only; the script beside the converter turns it on.
option(DILC_BUILD_CONVERTER "Also build dil/convert's converter" OFF)
if(DILC_BUILD_CONVERTER)
    add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../convert" converter)
endif()

# The app build passes DILC_OUTPUT_DIR and runs dilc from exactly there; see
# dil/CMakeLists.txt for why there is no install step. The $<0:> is an empty
# generator expression whose only job is to stop multi-config generators
# (Visual Studio) from appending /Release to the directory.
if(DILC_OUTPUT_DIR)
    set_target_properties(dilc PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${DILC_OUTPUT_DIR}$<0:>")
endif()
