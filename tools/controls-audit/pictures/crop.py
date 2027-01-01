# A closer look at one part of the audit pictures: the same box cut out of a
# page in several styles, enlarged, side by side.
#
#     python tools/controls-audit/pictures/crop.py <page-mode> <x,y,w,h> [zoom] [style ...]
#     python tools/controls-audit/pictures/crop.py time-light 280,40,120,120 3 simple neu
#
# Writes build/controls-audit-shots/crops/<page-mode>-<x>-<y>.png and prints its path.
import os
import sys

from PIL import Image, ImageDraw

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
SHOTS = os.environ.get('DIL_AUDIT_SHOTS') or os.path.join(ROOT, 'build', 'controls-audit-shots')
ALL = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']

name = sys.argv[1]
x, y, w, h = (int(v) for v in sys.argv[2].split(','))
zoom = int(sys.argv[3]) if len(sys.argv) > 3 else 2
styles = sys.argv[4:] or ALL
tiles = []
for st in styles:
    p = os.path.join(SHOTS, st, name + '.png')
    if os.path.exists(p):
        im = Image.open(p).convert('RGB').crop((x, y, x + w, y + h))
        tiles.append((st, im.resize((w * zoom, h * zoom), Image.NEAREST if zoom > 2 else Image.LANCZOS)))
band = 14
sheet = Image.new('RGB', (len(tiles) * (w * zoom + 4), h * zoom + band), '#ff00ff')
d = ImageDraw.Draw(sheet)
for n, (st, im) in enumerate(tiles):
    d.rectangle([n * (w * zoom + 4), 0, n * (w * zoom + 4) + w * zoom - 1, band - 1], fill='#202020')
    d.text((n * (w * zoom + 4) + 2, 1), st, fill='#ffffff')
    sheet.paste(im, (n * (w * zoom + 4), band))
os.makedirs(os.path.join(SHOTS, 'crops'), exist_ok=True)
out = os.path.join(SHOTS, 'crops', f'{name}-{x}-{y}.png')
sheet.save(out)
print(out)
