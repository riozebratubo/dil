"""Measures how centred each keypad glyph sits in its button, on the
calculatortheme shots (build/calctheme-shots/<variant>-portrait.png).

For each key of the simple pad it crops the button cell, finds the button's
own rectangle (pixels that differ from the page background), then the glyph's
ink inside it (pixels that differ from the button fill), and prints the
offset of the ink box's centre from the button rectangle's centre, in shot px
(~1 px per dp).

    python tests/regress/btn-align-1008/measure.py [variant ...]
"""
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(HERE, '..', '..', '..', 'build', 'calctheme-shots')

# The simple pad's key centres on the shots, from the calculatortheme app's tests/shots.ps1.
COLS = [60, 170, 280, 388]
ROWS = [456, 566, 674, 784, 894]
KEYS = {
    'AC': (0, 0), '%': (0, 2), 'div': (0, 3),
    '7': (1, 0), '8': (1, 1), 'mul': (1, 3),
    '4': (2, 0), 'minus': (2, 3),
    '1': (3, 0), 'plus': (3, 3),
    'pm': (4, 0), '0': (4, 1), 'dot': (4, 2), 'eq': (4, 3),
}
HALF_W, HALF_H = 52, 46


def rgb(px):
    return px[:3]


def dist2(a, b):
    return sum((x - y) ** 2 for x, y in zip(a, b))


def measure(img, cx, cy):
    crop = img.crop((cx - HALF_W, cy - HALF_H, cx + HALF_W, cy + HALF_H)).convert('RGB')
    w, h = crop.size
    data = crop.load()
    corners = [data[0, 0], data[w - 1, 0], data[0, h - 1], data[w - 1, h - 1]]
    bg = tuple(sum(c[i] for c in corners) // 4 for i in range(3))
    fill = data[w // 2, 4]  # inside the button, above the glyph
    if dist2(fill, bg) < 900:
        fill = data[w // 2, h - 5]
    # The button: pixels that are not the page background.
    bx0 = by0 = 10 ** 9
    bx1 = by1 = -1
    for y in range(h):
        for x in range(w):
            if dist2(data[x, y], bg) > 900:
                bx0, by0 = min(bx0, x), min(by0, y)
                bx1, by1 = max(bx1, x), max(by1, y)
    if bx1 < 0:
        return None
    # The ink: pixels inside the button that are neither fill nor background
    # (skip the button's own edge, where the corner rounding antialiases).
    ix0 = iy0 = 10 ** 9
    ix1 = iy1 = -1
    for y in range(by0 + 6, by1 - 5):
        for x in range(bx0 + 6, bx1 - 5):
            p = data[x, y]
            if dist2(p, fill) > 2500 and dist2(p, bg) > 2500:
                ix0, iy0 = min(ix0, x), min(iy0, y)
                ix1, iy1 = max(ix1, x), max(iy1, y)
    if ix1 < 0:
        return None
    bcx, bcy = (bx0 + bx1) / 2, (by0 + by1) / 2
    icx, icy = (ix0 + ix1) / 2, (iy0 + iy1) / 2
    return (icx - bcx, icy - bcy, bx1 - bx0 + 1, by1 - by0 + 1, ix1 - ix0 + 1, iy1 - iy0 + 1)


def main():
    variants = sys.argv[1:] or ['material', 'simple', 'material2', 'fluent', 'cupertino', 'materialyou']
    for v in variants:
        path = os.path.join(SHOTS, f'{v}-portrait.png')
        if not os.path.exists(path):
            print(f'{v}: no shot')
            continue
        img = Image.open(path)
        print(f'--- {v}')
        for name, (r, c) in KEYS.items():
            m = measure(img, COLS[c], ROWS[r])
            if m is None:
                print(f'  {name:6s}  ?')
                continue
            dx, dy, bw, bh, iw, ih = m
            print(f'  {name:6s}  dx {dx:+6.1f}  dy {dy:+6.1f}   button {bw}x{bh}  ink {iw}x{ih}')


if __name__ == '__main__':
    main()
