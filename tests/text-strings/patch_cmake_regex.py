"""Wires the REGEX keyword through dil/CMakeLists.txt and dil/preview/CMakeLists.txt
(one-off patch; kept as the record of what changed)."""
import os

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))


def patch(rel, pairs):
    p = os.path.join(ROOT, rel)
    s = open(p, encoding="utf-8").read()
    for old, new in pairs:
        assert s.count(old) == 1, (rel, old[:80], s.count(old))
        s = s.replace(old, new, 1)
    open(p, "w", encoding="utf-8", newline="\n").write(s)
    print("patched", rel)


patch("dil/CMakeLists.txt", [
    # dil_regex.cpp: every regexp goes through it; reached only by a screen using one.
    ('''              "${DIL_ROOT}/runtime/dil_unicode.cpp"
''', '''              "${DIL_ROOT}/runtime/dil_unicode.cpp"
              # A regexp's test/search/match/replace/split: reached only by a
              # screen that uses one. The parser and the interpreter a pattern
              # made while running needs are dil_add_regex()'s, for REGEX apps.
              "${DIL_ROOT}/runtime/dil_regex.cpp"
'''),
    # dil_add_regex()
    ('''# dil_add_pdfium() / dil_add_pdfium_preview(): PDFium's prebuilt binaries, for''',
     '''# dil_add_regex(): the regular-expression parser and interpreter, for the apps
# that say REGEX -- what RegExp() needs to take a pattern made while running. A
# pattern written out is compiled by dilc into C++ and needs neither.
function(dil_add_regex target)
    target_sources(${target} PRIVATE
        "${DIL_ROOT}/runtime/dil_regex_parse.cpp"
        "${DIL_ROOT}/runtime/dil_regex_run.cpp")
endfunction()

# dil_add_pdfium() / dil_add_pdfium_preview(): PDFium's prebuilt binaries, for'''),
    # dil_add_ui: REGEX option -> --regex
    ('''#            [STYLE <style>]
#            [REQUESTS <file.req>...] [REQUEST_NAMESPACE <ns>])
''', '''#            [STYLE <style>] [REGEX]
#            [REQUESTS <file.req>...] [REQUEST_NAMESPACE <ns>])
#
# REGEX tells dilc the app links the regular-expression engine (dil_add_regex()),
# so RegExp() may take a pattern made while running.
'''),
    ('''    cmake_parse_arguments(ARG "" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE"
                              "ASSETS;ICONS;REQUESTS" ${ARGN})''',
     '''    cmake_parse_arguments(ARG "REGEX" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE"
                              "ASSETS;ICONS;REQUESTS" ${ARGN})'''),
    ('''        if(ARG_MAX_LAYOUT_PASSES)
            list(APPEND _extra --max-layout-passes "${ARG_MAX_LAYOUT_PASSES}")
        endif()
        list(APPEND _extra ${_req_args})''',
     '''        if(ARG_MAX_LAYOUT_PASSES)
            list(APPEND _extra --max-layout-passes "${ARG_MAX_LAYOUT_PASSES}")
        endif()
        if(ARG_REGEX)
            list(APPEND _extra --regex)
        endif()
        list(APPEND _extra ${_req_args})'''),
    # dil_add_preview: REGEX option -> -DDIL_REGEX=ON
    ('''#                 [STYLE <style>] [SQL] [PDFIUM])
#
# Builds dil-preview.exe for the host''',
     '''#                 [STYLE <style>] [SQL] [PDFIUM] [REGEX])
#
# Builds dil-preview.exe for the host'''),
    ('''function(dil_add_preview)
    cmake_parse_arguments(ARG "SQL;PDFIUM" "NAMESPACE;FONT;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE"''',
     '''function(dil_add_preview)
    cmake_parse_arguments(ARG "SQL;PDFIUM;REGEX" "NAMESPACE;FONT;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE"'''),
    ('''                         -DDIL_MAX_LAYOUT_PASSES=${ARG_MAX_LAYOUT_PASSES}
''', '''                         -DDIL_MAX_LAYOUT_PASSES=${ARG_MAX_LAYOUT_PASSES}
                         -DDIL_REGEX=${ARG_REGEX}
'''),
    # dil_android_app
    ('''#                 [MAX_LAYOUT_PASSES <n>] [SQL] [PDFIUM] [FILE_PROVIDER]
#                 [SHARED_LIBS <file.so>...])''',
     '''#                 [MAX_LAYOUT_PASSES <n>] [SQL] [PDFIUM] [FILE_PROVIDER] [REGEX]
#                 [SHARED_LIBS <file.so>...])'''),
    ('''# SQL links dil::sql (dil/sql/dil_sql.h) and the SQLite it is written over into''',
     '''# REGEX links the regular-expression parser and interpreter, in the app and in
# the preview, so RegExp() may take a pattern made while running -- a search
# box's text, say. Without it dilc refuses such a call; a pattern written out,
# /[0-9]+/ or RegExp("[0-9]+"), is compiled to C++ and needs no engine at all.
#
# SQL links dil::sql (dil/sql/dil_sql.h) and the SQLite it is written over into'''),
    ('''    cmake_parse_arguments(ARG "SQL;PDFIUM;FILE_PROVIDER" "NAMESPACE;STYLE;MAX_LAYOUT_PASSES;REQUEST_NAMESPACE"''',
     '''    cmake_parse_arguments(ARG "SQL;PDFIUM;FILE_PROVIDER;REGEX" "NAMESPACE;STYLE;MAX_LAYOUT_PASSES;REQUEST_NAMESPACE"'''),
    ('''    if(ARG_ICONS)
        list(APPEND _ui_extra ICONS ${ARG_ICONS})
    endif()
''', '''    if(ARG_ICONS)
        list(APPEND _ui_extra ICONS ${ARG_ICONS})
    endif()
    if(ARG_REGEX)
        list(APPEND _ui_extra REGEX)
    endif()
'''),
    ('''    if(ARG_SQL)
        dil_add_sql(${_target})
    endif()
''', '''    if(ARG_SQL)
        dil_add_sql(${_target})
    endif()

    # The regular-expression engine, for RegExp() over a pattern made while running.
    if(ARG_REGEX)
        dil_add_regex(${_target})
    endif()
'''),
    ('''    if(ARG_SQL)
        list(APPEND _pv_extra SQL)
    endif()''',
     '''    if(ARG_SQL)
        list(APPEND _pv_extra SQL)
    endif()
    if(ARG_REGEX)
        list(APPEND _pv_extra REGEX)
    endif()'''),
])

patch("dil/preview/CMakeLists.txt", [
    ('''#   DIL_SQL                 optional: build dil::sql (and SQLite) into dil_runtime.dll
''', '''#   DIL_SQL                 optional: build dil::sql (and SQLite) into dil_runtime.dll
#   DIL_REGEX               optional: the regular-expression parser and interpreter,
#                            and dilc told so (--regex): RegExp() over a pattern made
#                            while running
'''),
    ('''if(DIL_MAX_LAYOUT_PASSES)
    list(APPEND _dilc_extra --max-layout-passes "${DIL_MAX_LAYOUT_PASSES}")
endif()''',
     '''if(DIL_MAX_LAYOUT_PASSES)
    list(APPEND _dilc_extra --max-layout-passes "${DIL_MAX_LAYOUT_PASSES}")
endif()
if(DIL_REGEX)
    list(APPEND _dilc_extra --regex)
endif()'''),
    ('''    "${DIL_DIR}/runtime/dil_unicode.cpp"   # full case mapping, folding, grapheme clusters
''', '''    "${DIL_DIR}/runtime/dil_unicode.cpp"   # full case mapping, folding, grapheme clusters
    "${DIL_DIR}/runtime/dil_regex.cpp"     # a regexp's test/search/match/replace/split
'''),
])
