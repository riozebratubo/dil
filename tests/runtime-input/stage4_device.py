# v6 stage 4 on the device: keys from `adb shell input`, a crop of the keys card
# after each step stacked into build/v6s4-device.png, and what the screen cannot
# show printed beside each step -- the music volume, and which activity is in
# front.
#
#   python tests/runtime-input/stage4_device.py
#
# Expects the app on the v6 page (tests/runtime-input/open_page.py 3) as it starts: A
# focused, catch off. MIUI drops some injected taps, so the catch button is
# pressed until its label changes.
import os
import re
import subprocess
import sys
import time

from PIL import Image, ImageChops, ImageDraw

ROOT   = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')
PKG    = 'com.example.imguimin'

CARD   = (0, 940, 1080, 1130)    # the cells, the catch button and the status line
LABEL  = (572, 960, 770, 1040)   # the catch button's label
CATCH  = (670, 1000)


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + [str(a) for a in args], capture_output=True,
                          text=True, errors='replace').stdout


def screen(name):
    png = subprocess.run([ADB, '-s', SERIAL, 'exec-out', 'screencap', '-p'],
                         capture_output=True).stdout
    path = os.path.join(ROOT, 'build', 'v6s4-device-%s.png' % name)
    with open(path, 'wb') as f:
        f.write(png)
    return Image.open(path).convert('RGB')


def volume():
    out = adb('shell', 'cmd', 'media_session', 'volume', '--stream', '3', '--get')
    m = re.search(r'volume is (\d+)', out)
    return int(m.group(1)) if m else out.strip().splitlines()[-1:] or '?'


def in_front():
    out = adb('shell', 'dumpsys', 'activity', 'activities')
    m = re.search(r'(?:topResumedActivity|mResumedActivity|ResumedActivity)[^\n]*?\{[^}]*? (\S+/\S+)', out)
    return m.group(1) if m else '?'


def press_catch(before):
    for attempt in range(4):
        adb('shell', 'input', 'tap', CATCH[0], CATCH[1])
        time.sleep(0.8)
        now = screen('catch-probe')
        if ImageChops.difference(now.crop(LABEL), before.crop(LABEL)).getbbox():
            return now, attempt + 1
    return now, 0


STEPS = [
    ('start',          None),
    ('right',          ('key', 'KEYCODE_DPAD_RIGHT')),
    ('right again',    ('key', 'KEYCODE_DPAD_RIGHT')),
    ('tab',            ('key', 'KEYCODE_TAB')),
    ('shift+tab',      ('combo', 'KEYCODE_SHIFT_LEFT', 'KEYCODE_TAB')),
    ('space',          ('key', 'KEYCODE_SPACE')),
    ('enter',          ('key', 'KEYCODE_ENTER')),
    ('volume up, off', ('key', 'KEYCODE_VOLUME_UP')),
    ('volume dn, off', ('key', 'KEYCODE_VOLUME_DOWN')),
    ('catch on',       ('catch',)),
    ('volume up, on',  ('key', 'KEYCODE_VOLUME_UP')),
    ('back, on',       ('key', 'KEYCODE_BACK')),
    ('ctrl+r',         ('combo', 'KEYCODE_CTRL_LEFT', 'KEYCODE_R')),
    ('catch off',      ('catch',)),
    ('back, off',      ('key', 'KEYCODE_BACK')),
]


def main():
    crops = []
    last  = screen('start')
    for label, action in STEPS:
        note = ''
        if action and action[0] == 'key':
            adb('shell', 'input', 'keyevent', action[1])
            time.sleep(0.8)
            last = screen(label.replace(' ', '-').replace(',', ''))
        elif action and action[0] == 'combo':
            out = adb('shell', 'input', 'keycombination', action[1], action[2]).strip()
            if out:
                note = 'keycombination: ' + out.splitlines()[0]
            time.sleep(0.8)
            last = screen(label.replace(' ', '-').replace('+', ''))
        elif action and action[0] == 'catch':
            last, tries = press_catch(last)
            note = 'label changed after %d tap(s)' % tries if tries else 'label never changed'
        vol   = volume()
        front = in_front()
        print('%-16s volume %-4s front %s %s' % (label, vol, front, note))
        crops.append((label, last.crop(CARD)))

    w = (CARD[2] - CARD[0]) // 2
    h = (CARD[3] - CARD[1]) // 2
    sheet = Image.new('RGB', (w + 150, h * len(crops)), (0, 0, 0))
    draw  = ImageDraw.Draw(sheet)
    for i, (label, im) in enumerate(crops):
        sheet.paste(im.resize((w, h)), (150, i * h))
        draw.text((6, i * h + h // 2 - 6), label, fill=(255, 255, 255))
    out = os.path.join(ROOT, 'build', 'v6s4-device.png')
    sheet.save(out)
    print('sheet', out)

    # Back with catch off sent the app away: bring it back.
    adb('shell', 'monkey', '-p', PKG, '-c', 'android.intent.category.LAUNCHER', '1')
    return 0


if __name__ == '__main__':
    sys.exit(main())
