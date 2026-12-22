# Frame pacing on the test device while something is flicked, from SurfaceFlinger.
#
#   python tests/runtime-input/pacing.py X Y0 Y1 [--flings N] [--ms M]
#
# Flings from X,Y0 to X,Y1 (screen px) N times (default 6), each over M ms
# (default 120), alternating direction, then reads the app's layer latency and
# reports the frames presented while it ran: how many, the display's refresh
# period, the intervals between presents, and how many took longer than one
# and a half refresh periods -- a missed frame.
#
# The app's buffer layer is the NativeActivity child with the highest #N, and
# `dumpsys SurfaceFlinger --list` wraps names in RequestedLayerState{...} on
# this Android version; the bare name is what --latency takes.
import os
import re
import subprocess
import sys
import time

ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')
APP    = 'com.example.dilmin/android.app.NativeActivity'
INT64_MAX = 9223372036854775807


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + [str(a) for a in args],
                          capture_output=True, text=True, errors='replace').stdout


def layer_name():
    names = []
    for line in adb('shell', 'dumpsys', 'SurfaceFlinger', '--list').splitlines():
        m = re.search(r'(' + re.escape(APP) + r'#(\d+))', line)
        if m:
            names.append((int(m.group(2)), m.group(1)))
    if not names:
        return None
    return max(names)[1]


USAGE = 'usage: python tests/runtime-input/pacing.py X Y0 Y1 [--flings N] [--ms M]'


def main(argv):
    pos    = []
    flings = 6
    ms     = 120
    i = 0
    while i < len(argv):
        if argv[i] == '--flings' and i + 1 < len(argv):
            flings = int(argv[i + 1])
            i += 2
        elif argv[i] == '--ms' and i + 1 < len(argv):
            ms = int(argv[i + 1])
            i += 2
        else:
            pos.append(argv[i])
            i += 1
    if len(pos) != 3:
        print(USAGE)
        return 2
    x, y0, y1 = (int(v) for v in pos)

    layer = layer_name()
    if not layer:
        print('no layer for %s; is the app in front?' % APP)
        return 1
    print('layer:', layer)

    adb('shell', 'dumpsys', 'SurfaceFlinger', '--latency-clear', "'%s'" % layer)
    start = time.time()
    for i in range(flings):
        a, b = (y0, y1) if i % 2 == 0 else (y1, y0)
        adb('shell', 'input', 'swipe', x, a, x, b, ms)
        time.sleep(0.35)
    time.sleep(0.5)
    took = time.time() - start

    lines = adb('shell', 'dumpsys', 'SurfaceFlinger', '--latency', "'%s'" % layer).split('\n')
    lines = [l.strip() for l in lines if l.strip()]
    if not lines:
        print('no latency data')
        return 1
    # The first line is the refresh period; frame lines are three integers. Other
    # lines -- counts of transactions and the like on newer Androids -- are skipped.
    period = int(lines[0])
    present = []
    for l in lines[1:]:
        parts = l.split()
        if len(parts) != 3 or not all(q.lstrip('-').isdigit() for q in parts):
            continue
        actual = int(parts[1])
        if actual in (0, INT64_MAX):
            continue
        present.append(actual)
    present.sort()

    # Only what was presented while the flings ran.
    cutoff = present[-1] - int(took * 1e9) if present else 0
    present = [p for p in present if p >= cutoff]
    gaps = [(b - a) / 1e6 for a, b in zip(present, present[1:])]
    if not gaps:
        print('not enough frames')
        return 1

    refresh_ms = period / 1e6
    missed = [g for g in gaps if g > refresh_ms * 1.5]
    gaps_sorted = sorted(gaps)
    print('refresh period  %.2f ms (%.1f Hz)' % (refresh_ms, 1000.0 / refresh_ms))
    print('frames          %d over %.2f s' % (len(present), took))
    print('interval        mean %.2f ms, median %.2f ms, worst %.2f ms' %
          (sum(gaps) / len(gaps), gaps_sorted[len(gaps_sorted) // 2], gaps_sorted[-1]))
    print('missed frames   %d (intervals over %.1f ms)' % (len(missed), refresh_ms * 1.5))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
