# v6 stage 5 on the device: touch selection in the name field -- a long press
# selects a word and shows DIL's handles and bar -- and then whatever taps are
# given, a screenshot after each, cropped around the field into
# build/v6s5-touch-<n>.png.
#
#   python tests/runtime-input/stage5_device_touch.py select            long press on the first word
#   python tests/runtime-input/stage5_device_touch.py tap X,Y [X,Y ...]  taps, a shot after each
#   python tests/runtime-input/stage5_device_touch.py drag X0,Y0,X1,Y1   a slow drag, a shot after
#   python tests/runtime-input/stage5_device_touch.py back               Back, to put the keyboard away
#
# MIUI drops some injected taps: compare the shots, and tap again when nothing
# changed.
import os
import subprocess
import sys
import time

from PIL import Image

ROOT   = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')
CROP   = (0, 1040, 1080, 1600)
NAME   = (200, 1335)


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + [str(a) for a in args], capture_output=True,
                          text=True, errors='replace').stdout


def shot(n):
    png  = subprocess.run([ADB, '-s', SERIAL, 'exec-out', 'screencap', '-p'], capture_output=True).stdout
    path = os.path.join(ROOT, 'build', 'v6s5-touch-%s-full.png' % n)
    with open(path, 'wb') as f:
        f.write(png)
    out = os.path.join(ROOT, 'build', 'v6s5-touch-%s.png' % n)
    Image.open(path).convert('RGB').crop(CROP).save(out)
    print('shot', out)


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    what = argv[0]
    if what == 'select':
        adb('shell', 'input', 'swipe', NAME[0], NAME[1], NAME[0], NAME[1], 900)
        time.sleep(0.8)
        shot('select')
    elif what == 'tap':
        for i, xy in enumerate(argv[1:]):
            x, y = xy.split(',')
            adb('shell', 'input', 'tap', x, y)
            time.sleep(0.8)
            shot('tap%d' % i)
    elif what == 'drag':
        x0, y0, x1, y1 = argv[1].split(',')
        adb('shell', 'input', 'swipe', x0, y0, x1, y1, 900)
        time.sleep(0.8)
        shot('drag')
    elif what == 'back':
        adb('shell', 'input', 'keyevent', 'KEYCODE_BACK')
        time.sleep(0.8)
        shot('back')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
