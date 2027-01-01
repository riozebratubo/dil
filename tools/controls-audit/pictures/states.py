# The state pictures (st-<nn>-<control>-<state>-<mode>.png, from audit_shots.cpp's
# Audit.states) as one table a style and mode: a row a control, the columns
# rest, hover, pressed, keyboard focus. Two styles side by side a sheet.
#
#     python tools/controls-audit/pictures/states.py
#
# Writes build/controls-audit-shots/sheets/states-<mode>-<1..4>.png.
import os
import re

from PIL import Image, ImageDraw

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
SHOTS = os.environ.get('DIL_AUDIT_SHOTS') or os.path.join(ROOT, 'build', 'controls-audit-shots')
OUT = os.path.join(SHOTS, 'sheets')
PAIRS = [('simple', 'material'), ('material2', 'materialp'), ('materialyou', 'fluent'), ('cupertino', 'neu')]
COLS = ['0rest', '1hover', '2pressed', '3focus']
CELL = 196


def table(style, mode):
    d = os.path.join(SHOTS, style)
    rows = {}
    for f in sorted(os.listdir(d)) if os.path.isdir(d) else []:
        m = re.match(r'st-(\d+)-(\w+)-(\w+)-' + mode + r'\.png$', f)
        if m:
            rows.setdefault((m.group(1), m.group(2)), {})[m.group(3)] = Image.open(os.path.join(d, f)).convert('RGB')
    if not rows:
        return None
    heights = [max(i.height for i in r.values()) for r in rows.values()]
    img = Image.new('RGB', (CELL * len(COLS), sum(heights) + 16), '#808080')
    draw = ImageDraw.Draw(img)
    draw.rectangle([0, 0, img.width, 15], fill='#202020')
    for c, col in enumerate(COLS):
        draw.text((c * CELL + 4, 2), f'{style} {col[1:]}', fill='#ffffff')
    y = 16
    for (key, r), h in zip(rows.items(), heights):
        for c, col in enumerate(COLS):
            if col in r:
                img.paste(r[col].crop((0, 0, min(CELL - 2, r[col].width), r[col].height)), (c * CELL, y))
        y += h
    return img


os.makedirs(OUT, exist_ok=True)
for mode in ('light', 'dark'):
    for n, pair in enumerate(PAIRS, 1):
        tabs = [t for t in (table(s, mode) for s in pair) if t]
        if not tabs:
            continue
        sheet = Image.new('RGB', (sum(t.width for t in tabs) + 6 * (len(tabs) - 1), max(t.height for t in tabs)), '#ff00ff')
        x = 0
        for t in tabs:
            sheet.paste(t, (x, 0))
            x += t.width + 6
        sheet.save(os.path.join(OUT, f'states-{mode}-{n}.png'))
print('state sheets in', OUT)
