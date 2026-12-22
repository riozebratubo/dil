"""Puts tests/apps-calculatortheme/shots.ps1's screenshots side by side: one row
per variant (DIL style), one column per scenario.

    python tests/apps-calculatortheme/montage.py [scenario ...] [--scale 0.4] [--out montage.png]

Reads and writes build/calctheme-shots/.
"""
import argparse
import os

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(HERE, '..', '..', 'build', 'calctheme-shots')
VARIANTS = ['material', 'simple', 'material2', 'fluent', 'cupertino', 'materialyou']

ap = argparse.ArgumentParser()
ap.add_argument('scenarios', nargs='*', default=['typing', 'sci', 'history', 'settings'])
ap.add_argument('--scale', type=float, default=0.4)
ap.add_argument('--out', default='montage.png')
args = ap.parse_args()

rows = [v for v in VARIANTS if os.path.exists(os.path.join(SHOTS, '%s-%s.png' % (v, args.scenarios[0])))]
first = Image.open(os.path.join(SHOTS, '%s-%s.png' % (rows[0], args.scenarios[0])))
w, h = int(first.width * args.scale), int(first.height * args.scale)
label = 90
m = Image.new('RGB', (label + w * len(args.scenarios), h * len(rows)), 'white')
d = ImageDraw.Draw(m)
for r, v in enumerate(rows):
    d.text((6, r * h + h // 2), v, fill='black')
    for c, s in enumerate(args.scenarios):
        p = os.path.join(SHOTS, '%s-%s.png' % (v, s))
        if os.path.exists(p):
            m.paste(Image.open(p).convert('RGB').resize((w, h)), (label + c * w, r * h))
out = os.path.join(SHOTS, args.out)
m.save(out)
print(out)
