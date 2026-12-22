# The controls DIL ships with are compiled alongside the app's own screens, and
# dilc is told where to find them.
import io

p = 'dil/CMakeLists.txt'
s = io.open(p, encoding='utf-8').read()

anchor = """# ---------------------------------------------------------------------------
# dil_add_ui(<target> <file.dil>... [NAMESPACE <ns>] [EMIT_TO <dir>]"""
assert anchor in s, 'section anchor'

block = '''# ---------------------------------------------------------------------------
# The controls DIL ships with
# ---------------------------------------------------------------------------
#
# dil/controls/*.dil are components written in DIL, and they are compiled the
# same way an app's own .dil is: dilc reads one because a screen wrote its name,
# and the class it generates has to exist somewhere. So they join the codegen
# list, and the linker drops what nothing reached -- an app that uses no Button
# ends up with no Button in it, at the cost of compiling one.
#
# A control the app declares itself wins: if one of its .dil files declares a
# component with the same name, the shipped one is left out entirely, so there
# is one class of that name rather than two.
function(_dil_controls out_var)
    set(_use "")
    file(GLOB _controls "${DIL_ROOT}/controls/*.dil")
    foreach(_ctl IN LISTS _controls)
        get_filename_component(_stem "${_ctl}" NAME_WE)

        # button.dil declares Button: the file name in CamelCase.
        string(REPLACE "_" ";" _parts "${_stem}")
        set(_name "")
        foreach(_part IN LISTS _parts)
            string(SUBSTRING "${_part}" 0 1 _first)
            string(SUBSTRING "${_part}" 1 -1 _rest)
            string(TOUPPER "${_first}" _first)
            set(_name "${_name}${_first}${_rest}")
        endforeach()

        set(_shadowed FALSE)
        foreach(_dil IN LISTS ARGN)
            file(STRINGS "${_dil}" _hit REGEX "^${_name}[ \\t]*:")
            if(_hit)
                set(_shadowed TRUE)
            endif()
        endforeach()

        if(NOT _shadowed)
            list(APPEND _use "${_ctl}")
        endif()
    endforeach()
    set(${out_var} "${_use}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# dil_add_ui(<target> <file.dil>... [NAMESPACE <ns>] [EMIT_TO <dir>]'''

s = s.replace(anchor, block, 1)

# ---- dil_add_ui: put the controls in the list, and tell dilc where they are --
old = """    set(_all_dil "")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)
        get_filename_component(_one "${_dil}" ABSOLUTE)
        list(APPEND _all_dil "${_one}")
    endforeach()

    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)"""
assert old in s, 'ui list anchor'
new = """    set(_all_dil "")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)
        get_filename_component(_one "${_dil}" ABSOLUTE)
        list(APPEND _all_dil "${_one}")
    endforeach()

    # The shipped controls compile like any other .dil, after the app's own so
    # that a name the app declares is seen first.
    _dil_controls(_ctl_files ${_all_dil})
    set(_sources ${ARG_UNPARSED_ARGUMENTS} ${_ctl_files})
    list(APPEND _all_dil ${_ctl_files})

    foreach(_dil IN LISTS _sources)"""
s = s.replace(old, new, 1)

old = """        set(_extra "")
        if(ARG_EMIT_TO)
            list(APPEND _extra --emit-to "${ARG_EMIT_TO}")
        endif()"""
assert old in s, 'extra anchor'
new = """        set(_extra --controls "${DIL_ROOT}/controls")
        if(ARG_EMIT_TO)
            list(APPEND _extra --emit-to "${ARG_EMIT_TO}")
        endif()"""
s = s.replace(old, new, 1)

# ---- dil_add_preview: the same list ----------------------------------------
old = """    set(_files "")
    set(_harness "${ARG_HARNESS}")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)
        get_filename_component(_abs "${_dil}" ABSOLUTE)
        list(APPEND _files "${_abs}")"""
assert old in s, 'preview list anchor'
new = """    set(_own "")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS)
        get_filename_component(_one "${_dil}" ABSOLUTE)
        list(APPEND _own "${_one}")
    endforeach()
    _dil_controls(_ctl_files ${_own})

    set(_files "")
    set(_harness "${ARG_HARNESS}")
    foreach(_dil IN LISTS ARG_UNPARSED_ARGUMENTS ITEMS ${_ctl_files})
        get_filename_component(_abs "${_dil}" ABSOLUTE)
        list(APPEND _files "${_abs}")"""
s = s.replace(old, new, 1)

old = """                         -DDIL_PREVIEW_OUTPUT_DIR=${_dir}/bin"""
assert old in s, 'preview args anchor'
new = """                         -DDIL_PREVIEW_OUTPUT_DIR=${_dir}/bin
                         -DDIL_CONTROLS_DIR=${DIL_ROOT}/controls"""
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('dil/CMakeLists ok')

# ---- the preview project passes --controls too ------------------------------
p = 'dil/preview/CMakeLists.txt'
s = io.open(p, encoding='utf-8').read()
old = """            ${DIL_UI_FILES} --namespace "${DIL_NAMESPACE}\""""
assert old in s, 'registry anchor'
s = s.replace(old, """            ${DIL_UI_FILES} --namespace "${DIL_NAMESPACE}\"""", 1)

# dilc invocations in the preview get --controls
import re
n = s.count('"${DILC_EXE}"')
s = s.replace('COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}"',
              'COMMAND "${DILC_EXE}" "${_abs}" -o "${_gen}" --controls "${DIL_CONTROLS_DIR}"', 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('preview CMakeLists ok; DILC_EXE mentions:', n)

# ---- dilc bakes in the default ---------------------------------------------
p = 'dil/compiler/CMakeLists.txt'
s = io.open(p, encoding='utf-8').read()
old = """# So dil_sema.cpp can say #include "dil/runtime/dil_png.h"."""
assert old in s, 'compiler include anchor'
new = """# Where dil/controls/*.dil live, for a dilc run that was not told. An absolute
# path baked into a build tool that never leaves this machine; --controls
# overrides it.
target_compile_definitions(dilc PRIVATE
    DILC_CONTROLS_DIR="${CMAKE_CURRENT_LIST_DIR}/../controls")

# So dil_sema.cpp can say #include "dil/runtime/dil_png.h"."""
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('compiler CMakeLists ok')
