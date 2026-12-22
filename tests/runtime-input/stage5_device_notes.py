# v6 stage 5 on the device: the notes TextEdit, with the outer list scrolled so
# it sits above the keyboard (tests/runtime-input/stage5_device_scroll.py 500, then
# -250). A tap focuses it; the input type and options Gboard is given are read
# from dumpsys; "copy me" is typed, Gboard's Enter key types a break, and a second
# line follows. Shots: build/v6s5-notes-*.png.
#
#   python tests/runtime-input/stage5_device_notes.py [X,Y of the field]
import os
import re
import subprocess
import sys
import time

from PIL import Image

ROOT   = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')
ENTER  = (994, 2184)   # Gboard's action key, which is Enter for more than one line


def adb(*args):
    return subprocess.run([ADB, '-s', SERIAL] + [str(a) for a in args], capture_output=True,
                          text=True, errors='replace').stdout


def shot(name, box=(0, 1000, 1080, 2400)):
    png  = subprocess.run([ADB, '-s', SERIAL, 'exec-out', 'screencap', '-p'], capture_output=True).stdout
    path = os.path.join(ROOT, 'build', 'v6s5-notes-%s-full.png' % name)
    with open(path, 'wb') as f:
        f.write(png)
    im = Image.open(path).convert('RGB').crop(box)
    im.resize((im.width // 2, im.height // 2)).save(os.path.join(ROOT, 'build', 'v6s5-notes-%s.png' % name))


def editor_info():
    out = adb('shell', 'dumpsys', 'input_method')
    m   = re.search(r'mCurrentEditorInfo:\s*inputType=(0x[0-9a-f]+) imeOptions=(0x[0-9a-f]+)', out)
    s   = re.search(r'mInputShown=(\w+)', out)
    return 'inputType=%s imeOptions=%s shown=%s' % (m.group(1) if m else '?', m.group(2) if m else '?',
                                                    s.group(1) if s else '?')


x, y = (int(v) for v in (sys.argv[1] if len(sys.argv) > 1 else '300,1300').split(','))
adb('shell', 'input', 'tap', x, y)
time.sleep(1.8)
print('focused  ', editor_info())
shot('focused')

adb('shell', 'input', 'text', 'copy%sme')
time.sleep(0.8)
adb('shell', 'input', 'tap', ENTER[0], ENTER[1])
time.sleep(0.8)
adb('shell', 'input', 'text', 'line2')
time.sleep(1.0)
print('typed    ', editor_info())
shot('typed')
