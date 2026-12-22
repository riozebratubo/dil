# v6 stage 4 in the preview: the shadowed name in the Escape check, then keys
# played with --key on the "v6 input" page, each run's console (which says
# whether the component accepted each key) printed and its screenshot saved.
#
#   python tests/runtime-input/stage4_preview_checks.py
#
# Coordinates are device px on the preview's default preset (1220 x 2712,
# 450 dpi). Shots go to build/v6s4-preview-*.png.
import os
import subprocess
import sys

from PIL import Image

sys.path.insert(0, os.path.dirname(__file__))
from patchlib import ROOT, patch

if '--no-fix' not in sys.argv:
    try:
        patch('dil/preview/dil_preview.cpp', [
            ("            for (const dil::input::KeyResult& r : dil::input::key_results())\n"
             "                if (r.serial == g.escape_serial)\n"
             "                    done = !r.accepted;\n",
             "            for (const dil::input::KeyResult& kr : dil::input::key_results())\n"
             "                if (kr.serial == g.escape_serial)\n"
             "                    done = !kr.accepted;\n"),
        ])
    except AssertionError as e:
        print('fix already applied or anchor moved:', str(e).splitlines()[0])

EXE    = os.path.join(ROOT, 'build', 'arm64-v8a', 'dil-preview', 'bin', 'dil-preview.exe')
COMMON = ['--no-watch', '--no-panel', '--set', 'page=3', '--frame-time', '16ms', '--frames', '150']
CATCH  = '686,1041'   # the "Catch" button

RUNS = {
    # Right twice (A to C), Tab round to A, Shift+Tab back to C, Space and Return
    # counted by the scope: C focused, keys 2.
    'nav': ['--key', 'Right', '--key', 'Right', '--key', 'Tab', '--key', 'Shift+Tab',
            '--key', 'Space', '--key', 'Return'],
    # Catch off: Back and VolumeUp go unaccepted; Ctrl+R is the Shortcut's.
    'free': ['--key', 'Space', '--key', 'Back', '--key', 'VolumeUp', '--key', 'Ctrl+R'],
    # Catch on: Back and VolumeDown are accepted and counted.
    'catch': ['--tap', CATCH, '--key', 'Back', '--key', 'VolumeDown'],
}


def main():
    # --no-run: only crop and stack the shots the last run saved.
    crops = []
    for name, keys in RUNS.items():
        bmp = os.path.join(ROOT, 'build', 'v6s4-preview-%s.bmp' % name)
        if '--no-run' not in sys.argv:
            out = subprocess.run([EXE] + COMMON + keys + ['--shot', bmp], capture_output=True,
                                 text=True, errors='replace', cwd=ROOT)
            print('==', name)
            for line in out.stdout.splitlines():
                if 'key ' in line or 'tapped' in line or 'error' in line.lower():
                    print('  ', line)
        if not os.path.exists(bmp):
            print('   no screenshot for', name)
            continue
        # The keys card and its status line, below the overlapping cards.
        im = Image.open(bmp).convert('RGB')
        w, h = im.size
        crops.append(im.crop((0, int(h * 0.345), w, int(h * 0.46))))

    if crops:
        sheet = Image.new('RGB', (crops[0].width, sum(c.height for c in crops)))
        y = 0
        for c in crops:
            sheet.paste(c, (0, y))
            y += c.height
        path = os.path.join(ROOT, 'build', 'v6s4-preview.png')
        sheet.save(path)
        print('sheet', path, '(%s, top to bottom)' % ', '.join(RUNS))
    return 0


if __name__ == '__main__':
    sys.exit(main())
