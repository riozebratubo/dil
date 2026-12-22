# Presses a point on the test device until the screen shows the press took.
#
#   python tests/runtime-layout/device_press.py X Y --expect PX,PY,RRGGBB [--tries 4] [--shot out.png]
#   python tests/runtime-layout/device_press.py --check PX,PY,RRGGBB [--shot out.png]
#
# X, Y are screen pixels, as a screenshot shows them. On <serial> (MIUI) a press
# injected with `input swipe` is sometimes taken away from the app by the
# system's gesture monitor, and ImGui then misses that press and sometimes the
# next; logcat on 2026-09-15 showed the presses that did arrive tapping DIL
# correctly. So a press is repeated until a pixel that should change has, and
# the screenshot of the result is kept.
import io
import os
import subprocess
import sys
import time

from PIL import Image

ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')
APP    = 'com.example.dilmin'


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + list(args), capture_output=True)


def screenshot(path):
    data = adb('exec-out', 'screencap', '-p').stdout
    if path:
        with open(path, 'wb') as f:
            f.write(data)
    return Image.open(io.BytesIO(data)).convert('RGB')


def parse_expect(text):
    px, py, hexs = text.split(',')
    want = (int(hexs[0:2], 16), int(hexs[2:4], 16), int(hexs[4:6], 16))
    return int(px), int(py), want


def matches(im, expect, tol=8):
    px, py, want = expect
    got = im.getpixel((px, py))
    return all(abs(a - b) <= tol for a, b in zip(got, want)), got


def main(argv):
    shot = None
    tries = 4
    expect = None
    check = None
    pos = []
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == '--shot':
            shot = argv[i + 1]; i += 2
        elif a == '--tries':
            tries = int(argv[i + 1]); i += 2
        elif a == '--expect':
            expect = parse_expect(argv[i + 1]); i += 2
        elif a == '--check':
            check = parse_expect(argv[i + 1]); i += 2
        else:
            pos.append(int(a)); i += 1

    if check:
        ok, got = matches(screenshot(shot), check)
        print('check %s: pixel is %02x%02x%02x' % ('ok' if ok else 'NOT met', *got))
        return 0 if ok else 1

    if len(pos) != 2 or not expect:
        print(__doc__)
        return 2

    # A dozing screen has no resumed activity and takes no touches: wake it.
    power = adb('shell', 'dumpsys', 'power').stdout.decode('utf-8', 'replace')
    if 'mWakefulness=Awake' not in power:
        adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
        time.sleep(1.5)

    # Never press into whatever else might be in front.
    top = adb('shell', 'dumpsys', 'activity', 'activities').stdout.decode('utf-8', 'replace')
    resumed = [l.strip() for l in top.splitlines() if 'topResumedActivity' in l]
    if not resumed or APP not in resumed[0]:
        print('%s is not in front (%s); not pressing' % (APP, resumed[0] if resumed else 'nothing resumed'))
        return 3

    x, y = pos
    for attempt in range(1, tries + 1):
        adb('shell', 'input', 'swipe', str(x), str(y), str(x), str(y), '250')
        time.sleep(1.5)
        ok, got = matches(screenshot(shot), expect)
        if ok:
            print('pressed %d,%d: took on attempt %d' % (x, y, attempt))
            return 0
        print('pressed %d,%d: attempt %d, pixel is %02x%02x%02x' % (x, y, attempt, *got))
    print('the press did not take after %d attempts' % tries)
    return 1


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
