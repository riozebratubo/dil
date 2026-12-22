# A drop lands at the end of the frame it was asked for, once the bindings that
# place the dragged thing have been recomputed: the test drives it the same way.
#
#   python tests/runtime-input/stage2_drop_land.py
from patchlib import patch

patch('tests/runtime-input/input-test.cpp', [
    ('    dil::drag_drop(chip, bag);\n'
     '    check(g_dropped == 1, "Drag.drop() drops it there");\n'
     '    check_near(g_drop_x, 50, "which says where, in the area\'s own pixels");\n'
     '    check_near(g_drop_y, 40, "on both axes");\n'
     '    check(!dil::drag_active(), "and the drag is over");\n'
     '    w.frame(page);\n'
     '    check(!basket.contains_drag(), "nothing is over it any more");\n',
     '    // Asked for in a handler, landed at the end of the frame: by then the\n'
     '    // dragged thing is where the screen shows it.\n'
     '    dil::drag_drop(chip, bag);\n'
     '    check(!dil::drag_active(), "asking for a drop ends the drag");\n'
     '    check(g_dropped == 0, "and nothing has landed yet");\n'
     '    w.frame(page);\n'
     '    check(g_dropped == 1, "Drag.drop() drops it there");\n'
     '    check_near(g_drop_x, 50, "which says where, in the area\'s own pixels");\n'
     '    check_near(g_drop_y, 40, "on both axes");\n'
     '    check(!basket.contains_drag(), "and nothing is over it any more");\n'),

    ('    dil::drag_drop(chip, bag);\n'
     '    check(g_dropped == 0, "and drop onto nothing");\n',
     '    dil::drag_drop(chip, bag);\n'
     '    w.frame(page);\n'
     '    check(g_dropped == 0, "and drop onto nothing");\n'),
])
