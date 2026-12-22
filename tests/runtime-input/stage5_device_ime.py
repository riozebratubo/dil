# v6 stage 5 on the device: Gboard typing into DIL's TextInput through the input
# method bridge -- key taps, a space that commits, a glide-typed word, backspace
# and Done -- with the text card cropped after each step into
# build/v6s5-dev.png, and the input method's own view of it printed.
#
#   python tests/runtime-input/stage5_device_ime.py
#
# Expects the app on the v6 page. Key positions are Gboard's English QWERTY at
# 1080 x 2400 on <serial>, read off a screenshot.
import os
import re
import subprocess
import sys
import time

from PIL import Image, ImageDraw

ROOT   = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')

KEYS = {
    'q': (60, 1800), 'w': (166, 1800), 'e': (272, 1800), 'r': (378, 1800), 't': (484, 1800),
    'y': (592, 1800), 'u': (698, 1800), 'i': (806, 1800), 'o': (912, 1800), 'p': (1020, 1800),
    'a': (114, 1928), 's': (220, 1928), 'd': (326, 1928), 'f': (432, 1928), 'g': (538, 1928),
    'h': (646, 1928), 'j': (752, 1928), 'k': (858, 1928), 'l': (964, 1928),
    'z': (220, 2054), 'x': (326, 2054), 'c': (432, 2054), 'v': (538, 2054), 'b': (644, 2054),
    'n': (752, 2054), 'm': (860, 2054),
    'shift': (84, 2054), 'back': (990, 2054), 'space': (592, 2184), 'done': (994, 2184),
}
NAME_FIELD = (380, 1335)
CARD       = (0, 1160, 1080, 1540)


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + [str(a) for a in args], capture_output=True,
                          text=True, errors='replace').stdout


def shot(name):
    png  = subprocess.run([ADB, '-s', SERIAL, 'exec-out', 'screencap', '-p'], capture_output=True).stdout
    path = os.path.join(ROOT, 'build', 'v6s5-dev-%s.png' % name)
    with open(path, 'wb') as f:
        f.write(png)
    return Image.open(path).convert('RGB')


def ime_state():
    out   = adb('shell', 'dumpsys', 'input_method')
    shown = re.search(r'mInputShown=(\w+)', out)
    sel   = re.search(r'mCursorSelStart=(-?\d+) mCursorSelEnd=(-?\d+) mCursorCandStart=(-?\d+) mCursorCandEnd=(-?\d+)', out)
    kind  = re.search(r'mCurrentEditorInfo:\s*inputType=(0x[0-9a-f]+)', out)
    return 'shown=%s type=%s sel=%s' % (shown.group(1) if shown else '?', kind.group(1) if kind else '?',
                                        ','.join(sel.groups()) if sel else '?')


def tap(key):
    x, y = KEYS[key]
    adb('shell', 'input', 'tap', x, y)
    time.sleep(0.3)


def glide(word):
    # One shell call, so the finger moves as one gesture: down on the first
    # letter, a few moves between each pair, up on the last.
    pts  = [KEYS[c] for c in word]
    cmds = ['input motionevent DOWN %d %d' % pts[0]]
    for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
        for k in range(1, 5):
            cmds.append('input motionevent MOVE %d %d' % (x0 + (x1 - x0) * k // 4, y0 + (y1 - y0) * k // 4))
    cmds.append('input motionevent UP %d %d' % pts[-1])
    adb('shell', '; '.join(cmds))


def main():
    adb('logcat', '-c')
    steps = []

    def step(label, action, wait=0.8):
        action()
        time.sleep(wait)
        im = shot(label.replace(' ', '-'))
        state = ime_state()
        print('%-14s %s' % (label, state))
        steps.append((label, im.crop(CARD)))

    step('focus', lambda: adb('shell', 'input', 'tap', NAME_FIELD[0], NAME_FIELD[1]), 1.5)
    step('keys hello', lambda: [tap(c) for c in 'hello'])
    step('space', lambda: tap('space'))
    step('glide world', lambda: glide('world'), 1.5)
    step('backspace', lambda: tap('back'))
    step('done', lambda: tap('done'), 1.2)

    w, h = (CARD[2] - CARD[0]) // 2, (CARD[3] - CARD[1]) // 2
    sheet = Image.new('RGB', (w + 120, h * len(steps)))
    draw  = ImageDraw.Draw(sheet)
    for i, (label, im) in enumerate(steps):
        sheet.paste(im.resize((w, h)), (120, i * h))
        draw.text((6, i * h + h // 2 - 6), label, fill=(255, 255, 255))
    out = os.path.join(ROOT, 'build', 'v6s5-dev.png')
    sheet.save(out)
    print('sheet', out)
    print(adb('logcat', '-d', '-s', 'AndroidRuntime:E', 'dil:*').strip()[-1500:])
    return 0


if __name__ == '__main__':
    sys.exit(main())
