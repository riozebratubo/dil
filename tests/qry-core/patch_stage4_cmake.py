def edit(p, pairs):
    s = open(p, newline='').read()
    crlf = '\r\n' in s
    s = s.replace('\r\n', '\n')
    for a, b in pairs:
        assert a in s, a[:70]
        s = s.replace(a, b, 1)
    if crlf:
        s = s.replace('\n', '\r\n')
    open(p, 'w', newline='').write(s)


edit(r'dil\CMakeLists.txt', [
    # support: the element, in an archive so a screen with no Query links none of it
    ('''              "${DIL_ROOT}/runtime/dil_request.cpp"
''', '''              "${DIL_ROOT}/runtime/dil_request.cpp"
              # The `Query` element, over dil::sql::qry: reached only by a screen
              # that writes one, which is an app that has SQL.
              "${DIL_ROOT}/runtime/dil_query.cpp"
'''),
    # the doc comment of dil_add_ui
    ('''#            [REQUESTS <file.req>...] [REQUEST_NAMESPACE <ns>])
#
# REGEX tells dilc''', '''#            [REQUESTS <file.req>...] [REQUEST_NAMESPACE <ns>]
#            [QUERIES <file.qry>...] [QUERY_NAMESPACE <ns>])
#
# QUERIES is REQUESTS for a `Query { query: "recentPosts" }`: the same .qry files
# the app declares its queries in (dil_add_queries()), so that dilc can check the
# id, the property names and what a handler reads of `result` where they are
# written. QUERY_NAMESPACE is the one those classes went into, `qry` by default.
#
# REGEX tells dilc'''),
    ('''    cmake_parse_arguments(ARG "REGEX" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE;COLORS"
                              "ASSETS;ICONS;REQUESTS;FONTS" ${ARGN})''',
     '''    cmake_parse_arguments(ARG "REGEX" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE;QUERY_NAMESPACE;COLORS"
                              "ASSETS;ICONS;REQUESTS;QUERIES;FONTS" ${ARGN})'''),
    ('''    set(_all_dil "")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)
        get_filename_component(_one "${_dil}" ABSOLUTE)
        list(APPEND _all_dil "${_one}")
    endforeach()
''', '''    # ...and a `Query`, the same way, against the .qry files.
    set(_qry_args "")
    set(_qry_files "")
    set(_qry_headers "")
    foreach(_qry IN LISTS ARG_QUERIES)
        get_filename_component(_one   "${_qry}" ABSOLUTE)
        get_filename_component(_qstem "${_qry}" NAME_WE)
        list(APPEND _qry_files "${_one}")
        list(APPEND _qry_args --queries "${_one}")
        list(APPEND _qry_headers "${_gen}/${_qstem}.qry.h")
    endforeach()
    if(_qry_args)
        set(_qns "qry")
        if(ARG_QUERY_NAMESPACE)
            set(_qns "${ARG_QUERY_NAMESPACE}")
        endif()
        list(APPEND _qry_args --query-namespace "${_qns}")
    endif()

    set(_all_dil "")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)
        get_filename_component(_one "${_dil}" ABSOLUTE)
        list(APPEND _all_dil "${_one}")
    endforeach()
'''),
    ('''        list(APPEND _extra ${_req_args})
''', '''        list(APPEND _extra ${_req_args} ${_qry_args})
'''),
    ('''            DEPENDS "${_abs}" ${_all_dil} ${_req_files} "${DILC_EXE}" dilc_host''',
     '''            DEPENDS "${_abs}" ${_all_dil} ${_req_files} ${_qry_files} "${DILC_EXE}" dilc_host'''),
    ('''    set(_headers ${_req_headers})
    foreach(_f IN LISTS _generated)''', '''    set(_headers ${_req_headers} ${_qry_headers})
    foreach(_f IN LISTS _generated)'''),
    # dil_android_app passes them on
    ('''    dil_add_ui(${_target} ${ARG_DIL} NAMESPACE ${ARG_NAMESPACE} ${_ui_extra})
''', '''    # ...and the .qry files, for a `Query`.
    if(ARG_QUERIES)
        list(APPEND _ui_extra QUERIES ${ARG_QUERIES})
        if(ARG_QUERY_NAMESPACE)
            list(APPEND _ui_extra QUERY_NAMESPACE ${ARG_QUERY_NAMESPACE})
        endif()
    endif()

    dil_add_ui(${_target} ${ARG_DIL} NAMESPACE ${ARG_NAMESPACE} ${_ui_extra})
'''),
])

edit(r'dil\preview\CMakeLists.txt', [
    ('''foreach(_dil IN LISTS DIL_UI_FILES)
    get_filename_component(_abs  "${_dil}" ABSOLUTE)
    get_filename_component(_stem "${_dil}" NAME_WE)
    get_filename_component(_name "${_dil}" NAME)

    add_custom_command(
        OUTPUT  "${_gen}/${_stem}.dil.h" "${_gen}/${_stem}.dil.cpp"
        COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}" --controls "${DIL_CONTROLS_DIR}" --style "${DIL_STYLE}"
                --namespace "${DIL_NAMESPACE}" ${_dilc_extra} ${_dilc_req_args}
        # Every UI file, because one may `import` another, and every .req, because
        # a Request element is resolved against them.
        DEPENDS "${_abs}" ${DIL_UI_FILES} ${DIL_REQ_FILES} "${DILC_EXE}"''',
     '''# ...and a `Query`, against the .qry files.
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
endif()

foreach(_dil IN LISTS DIL_UI_FILES)
    get_filename_component(_abs  "${_dil}" ABSOLUTE)
    get_filename_component(_stem "${_dil}" NAME_WE)
    get_filename_component(_name "${_dil}" NAME)

    add_custom_command(
        OUTPUT  "${_gen}/${_stem}.dil.h" "${_gen}/${_stem}.dil.cpp"
        COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}" --controls "${DIL_CONTROLS_DIR}" --style "${DIL_STYLE}"
                --namespace "${DIL_NAMESPACE}" ${_dilc_extra} ${_dilc_req_args} ${_dilc_qry_args}
        # Every UI file, because one may `import` another, and every .req and .qry,
        # because a Request or a Query element is resolved against them.
        DEPENDS "${_abs}" ${DIL_UI_FILES} ${DIL_REQ_FILES} ${DIL_QRY_FILES} "${DILC_EXE}"'''),
])
print('ok')
