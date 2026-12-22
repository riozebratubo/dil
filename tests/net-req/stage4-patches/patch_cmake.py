# Stage 4 build wiring: the .req files reach the .dil compile, and the Request
# element's runtime node joins dil_support.
#
# Kept because the stage was spliced in with it; run once, idempotent-checked
# by its own asserts.
import io
import sys

p = 'dil/CMakeLists.txt'
s = io.open(p, encoding='utf-8').read()


def rep(old, new):
    global s
    assert old in s, old[:70]
    s = s.replace(old, new, 1)


rep('''function(dil_add_ui target)
    cmake_parse_arguments(ARG "" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE" "ASSETS" ${ARGN})
''', '''function(dil_add_ui target)
    cmake_parse_arguments(ARG "" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE;REQUEST_NAMESPACE"
                              "ASSETS;REQUESTS" ${ARGN})
''')

rep('''    set(_gen "${CMAKE_BINARY_DIR}/gen")
    set(_generated "")

    set(_all_dil "")''', '''    set(_gen "${CMAKE_BINARY_DIR}/gen")
    set(_generated "")

    # A screen may hold a `Request`, naming a request by its id. dilc is given
    # the .req files when it compiles the .dil, so the element is checked --
    # and typed -- where it is written rather than on the device. The .req's
    # own code is written by dil_add_requests(); nothing is generated twice.
    set(_req_args "")
    set(_req_files "")
    set(_req_headers "")
    foreach(_req IN LISTS ARG_REQUESTS)
        get_filename_component(_one   "${_req}" ABSOLUTE)
        get_filename_component(_rstem "${_req}" NAME_WE)
        list(APPEND _req_files "${_one}")
        list(APPEND _req_args --requests "${_one}")
        list(APPEND _req_headers "${_gen}/${_rstem}.req.h")
    endforeach()
    if(_req_args)
        set(_rns "req")
        if(ARG_REQUEST_NAMESPACE)
            set(_rns "${ARG_REQUEST_NAMESPACE}")
        endif()
        list(APPEND _req_args --request-namespace "${_rns}")
    endif()

    set(_all_dil "")''')

rep('''        if(ARG_MAX_LAYOUT_PASSES)
            list(APPEND _extra --max-layout-passes "${ARG_MAX_LAYOUT_PASSES}")
        endif()

        add_custom_command(
            OUTPUT  "${_h}" "${_cpp}"
            COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}"
                    --namespace "${ARG_NAMESPACE}" ${_extra}
            # "${DILC_EXE}", the file, as well as the target: naming only the
            # target orders the builds but never re-runs codegen when dilc
            # itself changes. Every .dil in the UI, because one may `import`
            # another and dilc reads what it imports.
            DEPENDS "${_abs}" ${_all_dil} "${DILC_EXE}" dilc_host
            COMMENT "dilc ${_name}"
            VERBATIM)
''', '''        if(ARG_MAX_LAYOUT_PASSES)
            list(APPEND _extra --max-layout-passes "${ARG_MAX_LAYOUT_PASSES}")
        endif()
        list(APPEND _extra ${_req_args})

        add_custom_command(
            OUTPUT  "${_h}" "${_cpp}"
            COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}"
                    --namespace "${ARG_NAMESPACE}" ${_extra}
            # "${DILC_EXE}", the file, as well as the target: naming only the
            # target orders the builds but never re-runs codegen when dilc
            # itself changes. Every .dil in the UI, because one may `import`
            # another and dilc reads what it imports; and every .req, because a
            # Request element is resolved against them.
            DEPENDS "${_abs}" ${_all_dil} ${_req_files} "${DILC_EXE}" dilc_host
            COMMENT "dilc ${_name}"
            VERBATIM)
''')

# The generated .dil.h includes the generated .req.h, written by another command.
rep('''    set(_headers "")
    foreach(_f IN LISTS _generated)
        if(_f MATCHES "''' + chr(92) + chr(92) + '''.h$")
            list(APPEND _headers "${_f}")
        endif()
    endforeach()
''', '''    set(_headers ${_req_headers})
    foreach(_f IN LISTS _generated)
        if(_f MATCHES "''' + chr(92) + chr(92) + '''.h$")
            list(APPEND _headers "${_f}")
        endif()
    endforeach()
''')

rep('''    dil_add_ui(${_target} ${ARG_DIL} NAMESPACE ${ARG_NAMESPACE} ${_ui_extra})''',
    '''    # The .req files go to the UI compile as well as to their own: a `Request`
    # element names one of their blocks, and dilc checks it where it is written.
    if(ARG_REQUESTS)
        list(APPEND _ui_extra REQUESTS ${ARG_REQUESTS})
        if(ARG_REQUEST_NAMESPACE)
            list(APPEND _ui_extra REQUEST_NAMESPACE ${ARG_REQUEST_NAMESPACE})
        endif()
    endif()

    dil_add_ui(${_target} ${ARG_DIL} NAMESPACE ${ARG_NAMESPACE} ${_ui_extra})''')

rep('''              "${DIL_ROOT}/runtime/dil_timer.cpp"''',
    '''              "${DIL_ROOT}/runtime/dil_timer.cpp"
              "${DIL_ROOT}/runtime/dil_request.cpp"''')

io.open(p, 'w', encoding='utf-8').write(s)
sys.stdout.write('patched ' + p + '\n')
