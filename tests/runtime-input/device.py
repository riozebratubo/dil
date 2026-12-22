# Drives the test device for v6's checks, one command per call.
#
#   python tests/runtime-input/device.py wake                  wake the screen, say whether the app is in front
#   python tests/runtime-input/device.py shot out.png [x0,y0,x1,y1]
#                                                       screenshot, optionally cropped
#   python tests/runtime-input/device.py press X Y [ms]        a press held for ms (default 150)
#   python tests/runtime-input/device.py swipe X0 Y0 X1 Y1 [ms]
#   python tests/runtime-input/device.py key KEYCODE           adb shell input keyevent
#   python tests/runtime-input/device.py text "string"         adb shell input text
#
# Coordinates are screen pixels, as a screenshot shows them. Every input command
# refuses to run unless the app is the resumed activity, so a gesture never lands
# in another app. `input tap` does not register with this app (press and release
# arrive in one frame); a press is a zero-length swipe with a duration instead.
import io
import os
import subprocess
import sys
import time

ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')
APP    = 'com.example.dilmin'


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + [str(a) for a in args], capture_output=True)


def awake():
    power = adb('shell', 'dumpsys', 'power').stdout.decode('utf-8', 'replace')
    return 'mWakefulness=Awake' in power


def in_front():
    top = adb('shell', 'dumpsys', 'activity', 'activities').stdout.decode('utf-8', 'replace')
    resumed = [l.strip() for l in top.splitlines() if 'topResumedActivity' in l]
    return bool(resumed) and APP in resumed[0], (resumed[0] if resumed else 'nothing resumed')


def require_front():
    if not awake():
        adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
        time.sleep(1.5)
    ok, what = in_front()
    if not ok:
        print('%s is not in front (%s); not sending input' % (APP, what))
        sys.exit(3)


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    cmd = argv[0]

    if cmd == 'wake':
        if not awake():
            adb('shell', 'input', 'keyevent', 'KEYCODE_WAKEUP')
            time.sleep(1.5)
        ok, what = in_front()
        print('awake: %s; front: %s (%s)' % (awake(), ok, what))
        return 0 if ok else 1

    if cmd == 'shot':
        from PIL import Image
        data = adb('exec-out', 'screencap', '-p').stdout
        im = Image.open(io.BytesIO(data)).convert('RGB')
        if len(argv) > 2:
            x0, y0, x1, y1 = [int(v) for v in argv[2].split(',')]
            im = im.crop((x0, y0, x1, y1))
        im.save(argv[1])
        print('wrote %s %dx%d' % (argv[1], im.size[0], im.size[1]))
        return 0

    if cmd == 'press':
        require_front()
        x, y = int(argv[1]), int(argv[2])
        ms = int(argv[3]) if len(argv) > 3 else 150
        adb('shell', 'input', 'swipe', x, y, x, y, ms)
        print('pressed %d,%d for %d ms' % (x, y, ms))
        return 0

    if cmd == 'swipe':
        require_front()
        x0, y0, x1, y1 = [int(v) for v in argv[1:5]]
        ms = int(argv[5]) if len(argv) > 5 else 300
        adb('shell', 'input', 'swipe', x0, y0, x1, y1, ms)
        print('swiped %d,%d to %d,%d in %d ms' % (x0, y0, x1, y1, ms))
        return 0

    if cmd == 'key':
        require_front()
        adb('shell', 'input', 'keyevent', argv[1])
        print('key %s' % argv[1])
        return 0

    if cmd == 'text':
        require_front()
        adb('shell', 'input', 'text', argv[1])
        print('text %r' % argv[1])
        return 0

    print(__doc__)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
