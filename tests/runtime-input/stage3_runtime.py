# v6 stage 3, runtime: ScrollView moves out of dil.h and dil.cpp and is rebuilt
# on the new Flickable (dil_flick.h, dil_flick.cpp); ScrollBar and
# ScrollIndicator arrive in dil_scrollbar.cpp.
#
#   python tests/runtime-input/stage3_runtime.py
import io
from patchlib import ROOT, patch


def cut_between(path, start, end):
    """Removes everything from `start` up to, not including, `end`."""
    p = ROOT + path
    s = io.open(p, encoding='utf-8').read()
    assert s.count(start) == 1, '%s: start anchor found %d times' % (path, s.count(start))
    assert s.count(end) == 1, '%s: end anchor found %d times' % (path, s.count(end))
    a = s.index(start)
    b = s.index(end)
    assert b > a
    io.open(p, 'w', encoding='utf-8', newline='\n').write(s[:a] + s[b:])
    print('cut', path)


cut_between('dil/runtime/dil.h',
            '// A clipping viewport over one oversized child, with drag and flick inertia.\n',
            '// Time, rather than anything to look at: it sits in the element tree, takes no\n')

patch('dil/runtime/dil.h', [
    ('#include "dil/runtime/dil_handlers.h"\n',
     '#include "dil/runtime/dil_handlers.h"\n'
     '\n'
     '// Flickable, the ScrollView built on it, and their bars.\n'
     '#include "dil/runtime/dil_flick.h"\n'),
])

cut_between('dil/runtime/dil.cpp',
            '//-----------------------------------------------------------------------------\n'
            '// ScrollView\n'
            '//-----------------------------------------------------------------------------\n',
            '//-----------------------------------------------------------------------------\n'
            '// Frame helpers\n')

patch('dil/CMakeLists.txt', [
    ('              "${DIL_ROOT}/runtime/dil_drop.cpp"\n',
     '              "${DIL_ROOT}/runtime/dil_drop.cpp"\n'
     '              "${DIL_ROOT}/runtime/dil_flick.cpp"\n'
     '              "${DIL_ROOT}/runtime/dil_scrollbar.cpp"\n'),
])

patch('dil/preview/CMakeLists.txt', [
    ('    "${DIL_DIR}/runtime/dil_drop.cpp"      # Drag and DropArea\n',
     '    "${DIL_DIR}/runtime/dil_drop.cpp"      # Drag and DropArea\n'
     '    "${DIL_DIR}/runtime/dil_flick.cpp"     # Flickable, and ScrollView on it\n'
     '    "${DIL_DIR}/runtime/dil_scrollbar.cpp" # ScrollBar and ScrollIndicator\n'),
])

patch('tests/runtime-input/input-test.ps1', [
    ("'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_drop.cpp', 'dil_item.cpp',\n",
     "'dil_wheel.cpp', 'dil_mousearea.cpp', 'dil_drop.cpp', 'dil_flick.cpp',\n"
     "                                 'dil_scrollbar.cpp', 'dil_item.cpp',\n"),
])
