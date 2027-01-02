# Counts the handed-in green (#00c853) and magenta (#d500f9) inside each
# control of probes/tint-probe.dil, per style: "-" where a style draws none of
# a colour the control was given.
#
#     powershell tools/controls-audit/probes/run-eight.ps1 -Probes tint
#     python tools/controls-audit/tint_count.py
import os
import re

from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
OUT = os.path.join(ROOT, 'build', 'controls-audit-shots', 'eight')
ALL = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']
GREEN, MAGENTA = (0x00, 0xc8, 0x53), (0xd5, 0x00, 0xf9)
# What each control was given: g green, m magenta.
GIVEN = {'t_button': 'gm', 't_flat': 'm', 't_bg': 'g', 't_outline': 'g', 't_disabled': 'gm', 't_slider': 'g', 't_progress': 'g',
         't_busy': 'g', 't_busyAccent': 'g', 't_switch': 'g', 't_spin': 'gm', 't_combo': 'm', 't_tumbler': 'm', 't_tabs': 'gm',
         't_dots': 'gm', 'tf': 'gm', 'ta': 'gm', 't_place': 'm', 't_item': 'gm', 't_checkd': 'g', 't_label': 'm'}


def near(p, c, tol):
    return abs(p[0] - c[0]) <= tol and abs(p[1] - c[1]) <= tol and abs(p[2] - c[2]) <= tol


def hue_like(p, c):
    # A blend of the colour with a light or dark ground keeps its order of channels and a clear spread.
    order = sorted(range(3), key=lambda i: c[i])
    return p[order[2]] - p[order[0]] > 40 and p[order[2]] >= p[order[1]] >= p[order[0]] - 8 and \
        (c[order[1]] - c[order[0]] > 40) == (p[order[1]] - p[order[0]] > 20)


rows = {}
for st in ALL:
    txt = os.path.join(OUT, f'tint-{st}.txt')
    if not os.path.exists(txt):
        continue
    rects = {}
    for l in open(txt):
        m = re.match(r'PROBE rect (\S+) (-?\d+) (-?\d+) (\d+) (\d+)', l)
        if m:
            rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
    for cid, (x, y, w, h) in rects.items():
        pic = 'tint-area.png' if cid == 'ta' else 'tint-field.png'
        im = Image.open(os.path.join(OUT, st, pic)).convert('RGB').crop((x - 2, y - 2, x + w + 2, y + h + 2))
        px = list(im.getdata()) if not hasattr(im, 'get_flattened_data') else list(im.get_flattened_data())
        g = sum(1 for p in px if near(p, GREEN, 40) or hue_like(p, GREEN))
        m = sum(1 for p in px if near(p, MAGENTA, 40) or hue_like(p, MAGENTA))
        rows.setdefault(cid, {})[st] = (g, m)

print(f'{"green/magenta px":16}' + ''.join(f'{st[:11]:>13}' for st in ALL))
for cid, given in GIVEN.items():
    cells = []
    for st in ALL:
        g, m = rows.get(cid, {}).get(st, (None, None))
        if g is None:
            cells.append('?')
            continue
        a = ('-' if g == 0 else str(g)) if 'g' in given else ''
        b = ('-' if m == 0 else str(m)) if 'm' in given else ''
        cells.append(f'{a}/{b}')
    print(f'{cid:16}' + ''.join(f'{c:>13}' for c in cells))
