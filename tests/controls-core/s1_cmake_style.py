"""v10 stage 1: dil_add_ui(... STYLE simple|material) and the same for
dil_add_preview(); the controls come from dil/controls/<style> and
dil/controls/common."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')

p = Patch(os.path.join(ROOT, 'dil', 'CMakeLists.txt'))
p.rep(r'''# dil/controls/*.dil are components written in DIL, and they are compiled the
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
''', r'''# dil/controls/*/*.dil are components written in DIL, and they are compiled the
# same way an app's own .dil is: dilc reads one because a screen wrote its name,
# and the class it generates has to exist somewhere. So they join the codegen
# list, and the linker drops what nothing reached -- an app that uses no Button
# ends up with no Button in it, at the cost of compiling one.
#
# v10: controls come in styles. dil/controls/common holds what every style
# shares -- a control's behaviour and the holders its art goes in -- and
# dil/controls/<style> the art and the Theme global. A file in the style's
# directory wins over one of the same name in common/.
#
# A control the app declares itself wins: if one of its .dil files declares a
# component (or a global) with the same name, the shipped one is left out
# entirely, so there is one class of that name rather than two.
set(DIL_STYLES material simple)
set(DIL_DEFAULT_STYLE material)

function(_dil_check_style style)
    if(NOT style IN_LIST DIL_STYLES)
        message(FATAL_ERROR "DIL: unknown STYLE '${style}'; the styles are ${DIL_STYLES}")
    endif()
endfunction()

function(_dil_controls out_var style)
    set(_use "")
    file(GLOB _styled "${DIL_ROOT}/controls/${style}/*.dil")
    file(GLOB _common "${DIL_ROOT}/controls/common/*.dil")
    set(_controls ${_styled})
    foreach(_ctl IN LISTS _common)
        get_filename_component(_n "${_ctl}" NAME)
        if(NOT EXISTS "${DIL_ROOT}/controls/${style}/${_n}")
            list(APPEND _controls "${_ctl}")
        endif()
    endforeach()
    foreach(_ctl IN LISTS _controls)
        get_filename_component(_stem "${_ctl}" NAME_WE)
''')
p.rep(r'''            file(STRINGS "${_dil}" _hit REGEX "^${_name}[ \t]*:")''',
      r'''            file(STRINGS "${_dil}" _hit REGEX "^(global[ \t]+)?${_name}[ \t]*[:{]")''')
p.rep(r'''# dil_add_ui(<target> <file.dil>... [NAMESPACE <ns>] [EMIT_TO <dir>]
#            [MAX_LAYOUT_PASSES <n>] [ASSETS <dir>...])
#''', r'''# dil_add_ui(<target> <file.dil>... [NAMESPACE <ns>] [EMIT_TO <dir>]
#            [MAX_LAYOUT_PASSES <n>] [ASSETS <dir>...] [STYLE <style>])
#
# STYLE picks the look of the controls DIL ships with: `material` (the default)
# or `simple`. It is chosen at build time: only that style's controls are
# generated and linked. Light and dark, and the colours, change while running
# through the Theme global.
#''')
p.rep(r'''    cmake_parse_arguments(ARG "" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES" "ASSETS" ${ARGN})

    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "ui")
    endif()

    if(NOT TARGET dil_support)''', r'''    cmake_parse_arguments(ARG "" "NAMESPACE;EMIT_TO;MAX_LAYOUT_PASSES;STYLE" "ASSETS" ${ARGN})

    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "ui")
    endif()
    if(NOT ARG_STYLE)
        set(ARG_STYLE "${DIL_DEFAULT_STYLE}")
    endif()
    _dil_check_style("${ARG_STYLE}")

    if(NOT TARGET dil_support)''')
p.rep(r'''    _dil_controls(_ctl_files ${_all_dil})
    set(_sources ${ARG_UNPARSED_ARGUMENTS} ${_ctl_files})''',
      r'''    _dil_controls(_ctl_files "${ARG_STYLE}" ${_all_dil})
    set(_sources ${ARG_UNPARSED_ARGUMENTS} ${_ctl_files})''')
p.rep(r'''        set(_extra --controls "${DIL_ROOT}/controls")''',
      r'''        set(_extra --controls "${DIL_ROOT}/controls" --style "${ARG_STYLE}")''')
p.rep(r'''#                 [MAX_LAYOUT_PASSES <n>] [INCLUDES <dir>...] [HARNESS <cpp>...])''',
      r'''#                 [MAX_LAYOUT_PASSES <n>] [INCLUDES <dir>...] [HARNESS <cpp>...]
#                 [STYLE <style>])''')
p.rep(r'''    cmake_parse_arguments(ARG "" "NAMESPACE;FONT;MAX_LAYOUT_PASSES" "INCLUDES;HARNESS" ${ARGN})

    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "ui")
    endif()
''', r'''    cmake_parse_arguments(ARG "" "NAMESPACE;FONT;MAX_LAYOUT_PASSES;STYLE" "INCLUDES;HARNESS" ${ARGN})

    if(NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "ui")
    endif()
    if(NOT ARG_STYLE)
        set(ARG_STYLE "${DIL_DEFAULT_STYLE}")
    endif()
    _dil_check_style("${ARG_STYLE}")
''')
p.rep(r'''    _dil_controls(_ctl_files ${_own})''', r'''    _dil_controls(_ctl_files "${ARG_STYLE}" ${_own})''')
p.rep(r'''                         -DDIL_CONTROLS_DIR=${DIL_ROOT}/controls''',
      r'''                         -DDIL_CONTROLS_DIR=${DIL_ROOT}/controls
                         -DDIL_STYLE=${ARG_STYLE}''')
p.save()

p = Patch(os.path.join(ROOT, 'dil', 'preview', 'CMakeLists.txt'))
p.rep(r'''--controls "${DIL_CONTROLS_DIR}"''', r'''--controls "${DIL_CONTROLS_DIR}" --style "${DIL_STYLE}"''')
p.save()
print('ok')
