"""ROUTES through dil_app() on every platform and the preview."""
import os

root = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))


def patch(rel, pairs, counts=None):
    p = os.path.join(root, rel)
    s = open(p, encoding='utf-8').read()
    for i, (a, b) in enumerate(pairs):
        n = counts[i] if counts else 1
        if b in s and a not in s.replace(b, ''):
            continue
        assert s.count(a) == n, (rel, a[:100], s.count(a))
        s = s.replace(a, b)
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('patched', rel)


MULTI = ('"SOURCES;DIL;REQUESTS;QUERIES;ASSETS;',
         '"SOURCES;DIL;REQUESTS;QUERIES;ROUTES;ASSETS;')
UI_QRY = ("""        list(APPEND _ui_extra QUERIES ${ARG_QUERIES})
        if(ARG_QUERY_NAMESPACE)
            list(APPEND _ui_extra QUERY_NAMESPACE ${ARG_QUERY_NAMESPACE})
        endif()
    endif()
""", """        list(APPEND _ui_extra QUERIES ${ARG_QUERIES})
        if(ARG_QUERY_NAMESPACE)
            list(APPEND _ui_extra QUERY_NAMESPACE ${ARG_QUERY_NAMESPACE})
        endif()
    endif()
    # ...and the .nav files: the routes and the Navigator.
    if(ARG_ROUTES)
        list(APPEND _ui_extra ROUTES ${ARG_ROUTES})
    endif()
""")
PV_FOREACH = ('foreach(_k INCLUDES ICONS FONTS REQUESTS QUERIES EXTERNAL_SUBDIRS LIBS DEFINES)',
              'foreach(_k INCLUDES ICONS FONTS REQUESTS QUERIES ROUTES EXTERNAL_SUBDIRS LIBS DEFINES)')

for rel in ('dil/cmake/dil_windows.cmake',):
    patch(rel, [MULTI, UI_QRY])
for rel in ('dil/cmake/dil_ios.cmake', 'dil/cmake/dil_linux.cmake', 'dil/cmake/dil_macos.cmake'):
    patch(rel, [MULTI, UI_QRY, PV_FOREACH])

patch('dil/CMakeLists.txt', [
    MULTI,
    UI_QRY,
    ("""    if(ARG_QUERIES)
        list(APPEND _pv_extra QUERIES ${ARG_QUERIES})
        if(ARG_QUERY_NAMESPACE)
            list(APPEND _pv_extra QUERY_NAMESPACE ${ARG_QUERY_NAMESPACE})
        endif()
    endif()
""", """    if(ARG_QUERIES)
        list(APPEND _pv_extra QUERIES ${ARG_QUERIES})
        if(ARG_QUERY_NAMESPACE)
            list(APPEND _pv_extra QUERY_NAMESPACE ${ARG_QUERY_NAMESPACE})
        endif()
    endif()
    if(ARG_ROUTES)
        list(APPEND _pv_extra ROUTES ${ARG_ROUTES})
    endif()
"""),
    # dil_add_preview(): the .nav files, to the nested project.
    ("""                                "INCLUDES;HARNESS;REQUESTS;QUERIES;ICONS;FONTS;EXTERNAL_SUBDIRS;LIBS;DEFINES" ${ARGN})
""", """                                "INCLUDES;HARNESS;REQUESTS;QUERIES;ROUTES;ICONS;FONTS;EXTERNAL_SUBDIRS;LIBS;DEFINES" ${ARGN})
"""),
    ("""    string(REPLACE ";" "|" _qrys_arg "${_qrys}")
""", """    string(REPLACE ";" "|" _qrys_arg "${_qrys}")

    # The .nav files, and the app's link prefixes their
    # matcher strips.
    set(_navs "")
    foreach(_nav IN LISTS ARG_ROUTES)
        get_filename_component(_one "${_nav}" ABSOLUTE)
        list(APPEND _navs "${_one}")
        list(APPEND _watch "${_one}")
    endforeach()
    string(REPLACE ";" "|" _navs_arg "${_navs}")
    string(REPLACE ";" "," _nav_links_arg "${DIL_LINKS}")
"""),
    ("""                         -DDIL_QRY_FILES:STRING=${_qrys_arg}
""", """                         -DDIL_QRY_FILES:STRING=${_qrys_arg}
                         -DDIL_NAV_FILES:STRING=${_navs_arg}
                         -DDIL_NAV_LINKS:STRING=${_nav_links_arg}
"""),
])

patch('dil/preview/CMakeLists.txt', [
    ("""#   DIL_QRY_NAMESPACE       the namespace those are generated into (default: qry)
""", """#   DIL_QRY_NAMESPACE       the namespace those are generated into (default: qry)
#   DIL_NAV_FILES           optional .nav files -- the app's routes
#   DIL_NAV_LINKS           the app's link prefixes, comma separated (dil_app LINKS)
"""),
    ("""foreach(_dil IN LISTS DIL_UI_FILES)
    get_filename_component(_abs  "${_dil}" ABSOLUTE)
    get_filename_component(_stem "${_dil}" NAME_WE)
    get_filename_component(_name "${_dil}" NAME)

    add_custom_command(
        OUTPUT  "${_gen}/${_stem}.dil.h" "${_gen}/${_stem}.dil.cpp"
        COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}" --controls "${DIL_CONTROLS_DIR}" --style "${DIL_STYLE}"
                --namespace "${DIL_NAMESPACE}" ${_dilc_extra} ${_dilc_req_args} ${_dilc_qry_args}
        # Every UI file, because one may `import` another, and every .req and .qry,
        # because a Request or a Query element is resolved against them.
        DEPENDS "${_abs}" ${DIL_UI_FILES} ${DIL_REQ_FILES} ${DIL_QRY_FILES} "${DILC_EXE}"
""", """# ...and the routes: each .nav compiled into the UI's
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
"""),
    ("""foreach(_f IN LISTS _generated _req_generated _qry_generated)
""", """foreach(_f IN LISTS _generated _req_generated _qry_generated _nav_generated)
"""),
    ("""    ${_req_generated}
    ${_qry_generated}
""", """    ${_req_generated}
    ${_qry_generated}
    ${_nav_generated}
"""),
], counts=[1, 1, 1, 2])
