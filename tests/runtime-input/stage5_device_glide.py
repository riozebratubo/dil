# v6 stage 5 on the device, with Gboard already up on the name field: a glide
# typed as one fast swipe along the top row (t to o), then a long press on e
# with the screen captured while the finger is down, so Gboard's accent popup
# can be read, and the field after. Shots: build/v6s5-g-*.png.
#
#   python tests/runtime-input/stage5_device_glide.py
import os
import subprocess
import sys
import time

from PIL import Image

ROOT   = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')
CARD   = (0, 1160, 1080, 1540)


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + [str(a) for a in args], capture_output=True,
                          text=True, errors='replace').stdout


def shot(name, box):
    png  = subprocess.run([ADB, '-s', SERIAL, 'exec-out', 'screencap', '-p'], capture_output=True).stdout
    path = os.path.join(ROOT, 'build', 'v6s5-g-%s-full.png' % name)
    with open(path, 'wb') as f:
        f.write(png)
    Image.open(path).convert('RGB').crop(box).save(os.path.join(ROOT, 'build', 'v6s5-g-%s.png' % name))


shot('before', CARD)
adb('shell', 'input', 'swipe', 484, 1800, 912, 1800, 350)
time.sleep(1.5)
shot('glide', CARD)

adb('shell', 'input motionevent DOWN 272 1800; sleep 1.2; screencap -p /sdcard/dil_accents.png; sleep 0.3; input motionevent UP 272 1800')
subprocess.run([ADB, '-s', SERIAL, 'pull', '/sdcard/dil_accents.png',
                os.path.join(ROOT, 'build', 'v6s5-g-popup-full.png')], capture_output=True)
Image.open(os.path.join(ROOT, 'build', 'v6s5-g-popup-full.png')).convert('RGB').crop(
    (0, 1480, 1080, 2400)).save(os.path.join(ROOT, 'build', 'v6s5-g-popup.png'))
time.sleep(1.0)
shot('after-e', CARD)
print(adb('shell', 'dumpsys', 'input_method').count('mInputShown=true'), 'shown')
