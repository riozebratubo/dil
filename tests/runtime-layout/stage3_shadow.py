# v5 stage 3: locals named x and y in the positioners hide Item::x and
# Item::y, which MSVC's /W4 reports (C4458). Renamed, as stage 1 did in dil.cpp.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch_multi

patch_multi('dil/runtime/dil_flow.cpp', [
    ("            float x, y;\n", "            float at_x, at_y;\n", 1),
    ("                x = right_to_left ?", "                at_x = right_to_left ?", 2),
    ("                y = into->y", "                at_y = into->y", 2),
    ("Rect{ x, y, s.w, s.h }", "Rect{ at_x, at_y, s.w, s.h }", 1),
])
patch_multi('dil/runtime/dil_row.cpp', [
    ("const float x = rtl ? cursor - s.w : cursor;", "const float at_x = rtl ? cursor - s.w : cursor;", 1),
    ("it->arrange(c, Rect{ x, align_in(", "it->arrange(c, Rect{ at_x, align_in(", 1),
])
