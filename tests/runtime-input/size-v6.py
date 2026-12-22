# What v6's input runtime comes to in libmain.so, by translation unit, from the
# symbol table of the unstripped build.
#
#   python tests/runtime-input/size-v6.py [path/to/libmain.so]
#
# Read these as a floor, not a total: the app is built with -flto and
# --icf=all, so most handler code is inlined into the generated screen's
# constructor and flush() and never appears under a handler's own name. The
# stripped size before and after a stage is the honest number; this says which
# of the pieces kept a body of their own.
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SDK  = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk')

GROUPS = [
    ('input queue and routing (dil_input.cpp)',
     r'dil::input::|dil::route_input|dil::EventPoint|dil::PointerHandler|dil::drag_threshold|'
     r'dil::point_by_id|dil::\(anonymous namespace\)::(g_points|g_queue|g_frame|g_hits|hoverers|'
     r'find_point|forget|add_sample|deliver|hears|cancel_point|press|move_or_release|hover|wheel)\b'),
    ('TapHandler (dil_tap.cpp)', r'dil::TapHandler'),
    ('DragHandler (dil_drag.cpp)', r'dil::DragHandler'),
    ('PinchHandler (dil_pinch.cpp)', r'dil::PinchHandler'),
    ('Wheel + HoverHandler (dil_wheel.cpp)', r'dil::WheelHandler|dil::HoverHandler'),
    ('MouseArea (dil_mousearea.cpp)', r'dil::MouseArea'),
    ('Drag and DropArea (dil_drop.cpp)',
     r'dil::DropArea|dil::drag_|dil::\(anonymous namespace\)::(areas|held_at|area_under|keys_match|'
     r'g_source|g_drag|g_drop_item|g_drop_drag)\b'),
    ('ScrollView flick handler', r'dil::ScrollView::Flick'),
    ('hit testing', r'::hit\(|hit_children|hit_self'),
    ('Android forward_motion', r'dil::android::forward_motion|dil::android::\(anonymous namespace\)::(device_of|button_of)'),
]


def main(argv):
    so = argv[0] if argv else os.path.join(ROOT, 'build', 'arm64-v8a', 'libmain.so')
    ndk = sorted(os.listdir(os.path.join(SDK, 'ndk')))[-1]
    nm = os.path.join(SDK, 'ndk', ndk, 'toolchains', 'llvm', 'prebuilt', 'windows-x86_64', 'bin',
                      'llvm-nm.exe')
    out = subprocess.run([nm, '-C', '--print-size', '--size-sort', so],
                         capture_output=True, text=True, errors='replace').stdout

    totals = {g[0]: 0 for g in GROUPS}
    for line in out.splitlines():
        parts = line.split(None, 3)
        if len(parts) < 4 or parts[2].lower() not in ('t', 'w', 'd', 'b', 'r', 'v'):
            continue
        try:
            size = int(parts[1], 16)
        except ValueError:
            continue
        for label, pat in GROUPS:
            if re.search(pat, parts[3]):
                totals[label] += size
                break

    for label, _ in GROUPS:
        print('%-42s %7d bytes' % (label, totals[label]))
    print('%-42s %7d bytes' % ('named v6 symbols', sum(totals.values())))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
