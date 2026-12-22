# v6 stage 5 on the device: scroll the v6 page's outer list up by a swipe on its
# label, until the screen shows it moved -- MIUI drops some injected swipes --
# and save a crop of the text card at build/v6s5-scrolled.png.
#
#   python tests/runtime-input/stage5_device_scroll.py [DY]
import os
import subprocess
import sys
import time

from PIL import Image, ImageChops

ROOT   = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ADB    = os.path.join(os.environ['LOCALAPPDATA'], 'Android', 'Sdk', 'platform-tools', 'adb.exe')
SERIAL = os.environ.get('DIL_SERIAL', '<serial>')


def screen():
    png  = subprocess.run([ADB, '-s', SERIAL, 'exec-out', 'screencap', '-p'], capture_output=True).stdout
    path = os.path.join(ROOT, 'build', 'v6s5-scroll-probe.png')
    with open(path, 'wb') as f:
        f.write(png)
    return Image.open(path).convert('RGB')


dy     = int(sys.argv[1]) if len(sys.argv) > 1 else 500
before = screen()
for attempt in range(1, 5):
    subprocess.run([ADB, '-s', SERIAL, 'shell', 'input', 'swipe', '540', '1186', '540', str(1186 - dy), '700'],
                   capture_output=True)
    time.sleep(2.0)
    after = screen()
    if ImageChops.difference(before.crop((0, 1100, 1080, 1900)), after.crop((0, 1100, 1080, 1900))).getbbox():
        print('moved on attempt', attempt)
        break
else:
    print('never moved')
after.crop((0, 400, 1080, 1700)).resize((540, 650)).save(os.path.join(ROOT, 'build', 'v6s5-scrolled.png'))
after.save(os.path.join(ROOT, 'build', 'v6s5-scrolled-full.png'))
