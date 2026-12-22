# v6 stage 5 on the device, the other fields: a glide typed with one fast swipe,
# Gboard's accent popup on a long press, and the digits, password and code fields
# -- what input type each hands the input method, and what their validators let
# through. Crops go to build/v6s5-fields.png; the popup and the digit keyboard to
# build/v6s5-accents.png and build/v6s5-digits.png.
#
#   python tests/runtime-input/stage5_device_fields.py
import os
import re
import subprocess
import sys
import time

from PIL import Image, ImageDraw

ROOT   = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')

NAME, PIN, CODE, PASS = (380, 1335), (863, 1335), (336, 1468), (822, 1468)
CARD     = (0, 1160, 1080, 1540)
KEYBOARD = (0, 1480, 1080, 2400)


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + [str(a) for a in args], capture_output=True,
                          text=True, errors='replace').stdout


def shot(name):
    png  = subprocess.run([ADB, '-s', SERIAL, 'exec-out', 'screencap', '-p'], capture_output=True).stdout
    path = os.path.join(ROOT, 'build', 'v6s5-f-%s.png' % name)
    with open(path, 'wb') as f:
        f.write(png)
    return Image.open(path).convert('RGB')


def ime_type():
    out = adb('shell', 'dumpsys', 'input_method')
    t   = re.search(r'mCurrentEditorInfo:\s*inputType=(0x[0-9a-f]+)', out)
    s   = re.search(r'mInputShown=(\w+)', out)
    return 'inputType=%s shown=%s' % (t.group(1) if t else '?', s.group(1) if s else '?')


def tap(p):
    adb('shell', 'input', 'tap', p[0], p[1])


def main():
    crops = []

    def keep(label, im):
        crops.append((label, im.crop(CARD)))
        print('%-16s %s' % (label, ime_type()))

    tap(NAME)
    time.sleep(1.5)
    keep('name focused', shot('name'))

    # t, along the top row, to o: one gesture, fast enough to be a glide.
    adb('shell', 'input', 'swipe', 484, 1800, 912, 1800, 350)
    time.sleep(1.5)
    keep('glide t-o', shot('glide'))

    # A long press on e: the popup, while the finger is still down.
    adb('shell', 'input motionevent DOWN 272 1800; sleep 1.2; screencap -p /sdcard/dil_accents.png; input motionevent UP 272 1800')
    subprocess.run([ADB, '-s', SERIAL, 'pull', '/sdcard/dil_accents.png',
                    os.path.join(ROOT, 'build', 'v6s5-f-accents-full.png')], capture_output=True)
    Image.open(os.path.join(ROOT, 'build', 'v6s5-f-accents-full.png')).crop(KEYBOARD).save(
        os.path.join(ROOT, 'build', 'v6s5-accents.png'))
    time.sleep(0.8)
    keep('long press e', shot('after-e'))

    tap(PIN)
    time.sleep(1.5)
    im = shot('pin')
    im.crop(KEYBOARD).save(os.path.join(ROOT, 'build', 'v6s5-digits.png'))
    keep('pin focused', im)
    adb('shell', 'input', 'text', '4a2')
    time.sleep(0.8)
    keep('pin 4a2', shot('pin-typed'))

    tap(PASS)
    time.sleep(1.5)
    keep('pass focused', shot('pass'))
    adb('shell', 'input', 'text', 'abc')
    time.sleep(0.8)
    keep('pass abc', shot('pass-typed'))

    tap(CODE)
    time.sleep(1.5)
    keep('code focused', shot('code'))
    adb('shell', 'input', 'text', 'AB-123')
    time.sleep(0.8)
    keep('code AB-123', shot('code-typed'))
    adb('shell', 'input', 'text', '4')
    time.sleep(0.8)
    keep('code then 4', shot('code-more'))

    w, h  = (CARD[2] - CARD[0]) // 2, (CARD[3] - CARD[1]) // 2
    sheet = Image.new('RGB', (w + 130, h * len(crops)))
    draw  = ImageDraw.Draw(sheet)
    for i, (label, im) in enumerate(crops):
        sheet.paste(im.resize((w, h)), (130, i * h))
        draw.text((6, i * h + h // 2 - 6), label, fill=(255, 255, 255))
    sheet.save(os.path.join(ROOT, 'build', 'v6s5-fields.png'))
    print('sheets build/v6s5-fields.png, build/v6s5-accents.png, build/v6s5-digits.png')
    print(adb('logcat', '-d', '-s', 'AndroidRuntime:E').strip()[-800:])
    return 0


if __name__ == '__main__':
    sys.exit(main())
