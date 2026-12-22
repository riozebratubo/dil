"""ROUTES in dil_add_ui() and dil_add_test()."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))


def patch(rel, pairs):
    p = os.path.join(root, rel)
    s = open(p, encoding='utf-8').read()
    for a, b in pairs:
        if b in s:
            continue
        assert s.count(a) == 1, (rel, a[:90])
        s = s.replace(a, b, 1)
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('patched', rel)


patch('dil/CMakeLists.txt', [
    ("""#            [QUERIES <file.qry>...] [QUERY_NAMESPACE <ns>])
#
""", """#            [QUERIES <file.qry>...] [QUERY_NAMESPACE <ns>]
#            [ROUTES <file.nav>...])
#
# ROUTES names the .nav files the app declares its routes in:
# each is lowered to a global in the UI's namespace -- <stem>.nav.h and .cpp,
# its typed route functions, `current`, the link matcher -- and every .dil is
# compiled against them, so `Nav.book(42)` and a `Navigator { routes: Nav }`
# are checked where they are written. DIL_LINKS (dil_app LINKS) gives the
# matcher its prefixes. An app with no ROUTES gets none of it.
#
"""),
    ("""    cmake_parse_arguments(ARG "REGEX" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE;QUERY_NAMESPACE;COLORS;FONT_SIZES"
                              "ASSETS;ICONS;REQUESTS;QUERIES;FONTS" ${ARGN})
""", """    cmake_parse_arguments(ARG "REGEX" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE;QUERY_NAMESPACE;COLORS;FONT_SIZES"
                              "ASSETS;ICONS;REQUESTS;QUERIES;FONTS;ROUTES" ${ARGN})
"""),
    ("""    set(_all_dil "")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)
""", """    # ...and the routes: each .nav is compiled here, into the
    # UI's namespace, and every .dil sees its global.
    set(_nav_args "")
    set(_nav_files "")
    set(_nav_generated "")
    set(_nav_links "")
    if(DIL_LINKS)
        string(REPLACE ";" "," _links_csv "${DIL_LINKS}")
        set(_nav_links --links "${_links_csv}")
    endif()
    foreach(_nav IN LISTS ARG_ROUTES)
        get_filename_component(_one   "${_nav}" ABSOLUTE)
        get_filename_component(_nstem "${_nav}" NAME_WE)
        list(APPEND _nav_files "${_one}")
        list(APPEND _nav_args --routes "${_one}")
        set(_nav_emit "")
        if(ARG_EMIT_TO)
            set(_nav_emit --emit-to "${ARG_EMIT_TO}")
        endif()
        add_custom_command(
            OUTPUT  "${_gen}/${_nstem}.nav.h" "${_gen}/${_nstem}.nav.cpp"
            COMMAND "${DILC_EXE}" "${_one}" -o "${_gen}" --namespace "${ARG_NAMESPACE}"
                    ${_nav_links} ${_nav_emit} ${DIL_DILC_DEBUG_ARGS}
            DEPENDS "${_one}" "${DILC_EXE}" dilc_host
            COMMENT "dilc ${_nstem}.nav"
            VERBATIM)
        list(APPEND _nav_generated "${_gen}/${_nstem}.nav.h" "${_gen}/${_nstem}.nav.cpp")
    endforeach()

    set(_all_dil "")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)
"""),
    ("""        list(APPEND _extra ${_req_args} ${_qry_args})
""", """        list(APPEND _extra ${_req_args} ${_qry_args} ${_nav_args})
"""),
    ("""            DEPENDS "${_abs}" ${_all_dil} ${_req_files} ${_qry_files} "${DILC_EXE}" dilc_host
            COMMENT "dilc ${_name}"
""", """            DEPENDS "${_abs}" ${_all_dil} ${_req_files} ${_qry_files} ${_nav_files} "${DILC_EXE}" dilc_host
            COMMENT "dilc ${_name}"
"""),
    ("""    # One .dil that imports another includes its generated header, and that
    # header is written by a different command. Saying so keeps a clean build
""", """    list(APPEND _generated ${_nav_generated})

    # One .dil that imports another includes its generated header, and that
    # header is written by a different command. Saying so keeps a clean build
"""),
])

patch('dil/test/dil_test.cmake', [
    ("""# [IMAGE_WEBP] [IMAGE_AVIF] [IMAGE_HEIC]
#                            dil_app()'s picture formats (dil_image_formats.cmake)
""", """# [IMAGE_WEBP] [IMAGE_AVIF] [IMAGE_HEIC]
#                            dil_app()'s picture formats (dil_image_formats.cmake)
# [ROUTES <file.nav>...]     dil_app()'s: the app's routes
# [LINKS <prefix>...]        dil_app()'s link prefixes, for Nav.open() and <route>Url()
"""),
    ("""        "SOURCES;LIBS;INCLUDES;DEFINES;LABELS;ARGS;DIL" ${ARGN})
""", """        "SOURCES;LIBS;INCLUDES;DEFINES;LABELS;ARGS;DIL;ROUTES;LINKS" ${ARGN})
"""),
    ("""        dil_add_ui(${name} ${T_DIL} NAMESPACE "${T_DIL_NAMESPACE}" STYLE "${T_DIL_STYLE}")
""", """        set(_t_routes "")
        if(T_ROUTES)
            set(_t_routes ROUTES ${T_ROUTES})
        endif()
        set(DIL_LINKS ${T_LINKS})
        dil_add_ui(${name} ${T_DIL} NAMESPACE "${T_DIL_NAMESPACE}" STYLE "${T_DIL_STYLE}" ${_t_routes})
"""),
])
