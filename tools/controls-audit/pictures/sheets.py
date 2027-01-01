# Lays the audit pictures of every style side by side: for each page and mode,
# sheets of four styles, each picture under its style's name.
#
#     python tools/controls-audit/pictures/sheets.py [page ...]
#
# Reads build/controls-audit-shots/<style>/<page>-<light|dark>.png and writes
# build/controls-audit-shots/sheets/<page>-<mode>-<a|b>.png.
import os
import sys

from PIL import Image, ImageDraw

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
SHOTS = os.environ.get('DIL_AUDIT_SHOTS') or os.path.join(ROOT, 'build', 'controls-audit-shots')
OUT = os.path.join(SHOTS, 'sheets')
GROUPS = {'a': ['simple', 'material', 'material2', 'materialp'],
          'b': ['materialyou', 'fluent', 'cupertino', 'neu']}


def used_height(img):
    # The rows down to the last one that is not all the colour of the bottom-left pixel.
    w, h = img.size
    px = img.load()
    foot = px[0, h - 1]
    y = h - 1
    while y > 0 and all(px[x, y] == foot for x in range(0, w, 3)):
        y -= 1
    return min(h, y + 17)


def main():
    os.makedirs(OUT, exist_ok=True)
    only = set(sys.argv[1:])
    names = set()
    for style in sum(GROUPS.values(), []):
        d = os.path.join(SHOTS, style)
        if os.path.isdir(d):
            names.update(f[:-4] for f in os.listdir(d) if f.endswith('.png') and '.actual' not in f and '.diff' not in f)
    for name in sorted(names):
        if only and not any(name.startswith(o) for o in only):
            continue
        for tag, styles in GROUPS.items():
            imgs = []
            for style in styles:
                p = os.path.join(SHOTS, style, name + '.png')
                imgs.append((style, Image.open(p).convert('RGB') if os.path.exists(p) else None))
            if not any(i for _, i in imgs):
                continue
            w = max(i.width for _, i in imgs if i)
            h = max(used_height(i) for _, i in imgs if i)
            imgs = [(st, i.crop((0, 0, i.width, h)) if i else None) for st, i in imgs]
            gap, band = 6, 18
            sheet = Image.new('RGB', (len(imgs) * (w + gap) - gap, h + band), '#ff00ff')
            draw = ImageDraw.Draw(sheet)
            for n, (style, img) in enumerate(imgs):
                x = n * (w + gap)
                draw.rectangle([x, 0, x + w - 1, band - 1], fill='#202020')
                draw.text((x + 4, 3), f'{style}  {name}', fill='#ffffff')
                if img:
                    sheet.paste(img, (x, band))
            sheet.save(os.path.join(OUT, f'{name}-{tag}.png'))
    print('sheets in', OUT)


main()
