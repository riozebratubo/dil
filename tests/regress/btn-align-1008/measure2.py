"""The exact version of measure.py: reads align-<variant>.png and the
accessibility dump align-<variant>.txt (button boxes in dp) that shoot.ps1
wrote in the same run, and reports each keypad glyph's ink centre against its
button's true centre -- no edge detection, so neither a shadow nor a
low-contrast fill can bias it.

dp -> shot px is 1.0433 (the calculatortheme app's tests/shots.ps1 measured it), plus a
per-shot offset (the window's own origin), calibrated off the '=' key: its
fill is saturated colour in every style, so its box is found by colour alone.

    python tests/regress/btn-align-1008/measure2.py [variant ...]
"""
import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(HERE, '..', '..', '..', 'build', 'calctheme-shots')
K = 1.0433
MARGIN_DP = 7          # stay clear of the edge, its rounding and its outline
KEYS = ['AC', '%', '7', '8', '9', '4', '5', '6', '1', '2', '3', '0', '.',
        '÷', '×', '−', '+', '=', '±']


def lum(px):
    r, g, b = px[:3]
    return (r * 54 + g * 183 + b * 19) >> 8


def sat(px):
    r, g, b = px[:3]
    return max(r, g, b) - min(r, g, b)


def boxes(path):
    out = []
    with open(path, encoding='utf-8') as f:
        for line in f:
            if line.startswith('#'):
                continue
            parts = line.rstrip('\n').split(' ')
            if len(parts) < 7 or parts[1] != 'Button':
                continue
            name = ' '.join(parts[6:])
            out.append((name, float(parts[2]), float(parts[3]), float(parts[4]), float(parts[5])))
    return out


def calibrate(img, eq):
    """The shot-px offset of the = key's dp box, anchored on the right and
    bottom edges of every saturated pixel in the keypad's half of the shot:
    whatever else is saturated there (a style may draw its button text in
    colour), nothing sits right of or below the = key's fill."""
    data = img.load()
    sx1 = sy1 = -1
    for py in range(int(img.height * 0.4), img.height):
        for px in range(img.width):
            if sat(data[px, py]) > 60:
                sx1 = max(sx1, px)
                sy1 = max(sy1, py)
    if sx1 < 0:
        return None
    return (sx1 + 1 - (eq[1] + eq[3]) * K, sy1 + 1 - (eq[2] + eq[4]) * K)


def measure(img, x, y, w, h, ox, oy):
    m = MARGIN_DP * K
    x0, y0 = int((x + m) * K + ox), int((y + m) * K + oy)
    x1, y1 = int((x + w - m) * K + ox), int((y + h - m) * K + oy)
    if x0 < 0 or y0 < 0 or x1 > img.width or y1 > img.height:
        return None
    data = img.load()
    # The fill: the commonest luminance on the scan's top row.
    fills = {}
    for px in range(x0, x1):
        v = lum(data[px, y0])
        fills[v] = fills.get(v, 0) + 1
    fill = max(fills, key=fills.get)
    ix0 = iy0 = 10 ** 9
    ix1 = iy1 = -1
    for py in range(y0, y1):
        for px in range(x0, x1):
            if abs(lum(data[px, py]) - fill) > 60:
                ix0, iy0 = min(ix0, px), min(iy0, py)
                ix1, iy1 = max(ix1, px), max(iy1, py)
    if ix1 < 0:
        return None
    bcx, bcy = (x + w / 2) * K + ox, (y + h / 2) * K + oy
    if os.environ.get('BTN_ALIGN_RAW'):
        print(f'    raw: box y {y * K + oy:7.2f}..{(y + h) * K + oy:7.2f}  ink y {iy0}..{iy1 + 1}'
              f'  (ink top {iy0 - (y * K + oy):+.2f}, bottom {iy1 + 1 - ((y + h) * K + oy):+.2f} from box edges)')
    return ((ix0 + ix1 + 1) / 2 - bcx, (iy0 + iy1 + 1) / 2 - bcy)


def main():
    variants = sys.argv[1:] or ['material', 'simple', 'material2', 'fluent', 'cupertino', 'materialyou']
    for v in variants:
        png = os.path.join(SHOTS, f'align-{v}.png')
        txt = os.path.join(SHOTS, f'align-{v}.txt')
        if not (os.path.exists(png) and os.path.exists(txt)):
            print(f'{v}: missing')
            continue
        img = Image.open(png).convert('RGB')
        bs = boxes(txt)
        eq = [b for b in bs if b[0] == '=']
        if not eq:
            print(f'{v}: no = key in the tree')
            continue
        cal = calibrate(img, eq[0])
        if cal is None:
            print(f'{v}: could not calibrate off the = key')
            continue
        ox, oy = cal
        print(f'--- {v}  (offset {ox:+.1f},{oy:+.1f} px)')

        # Does the drawn fill sit where the button's box says? The ÷ key's
        # saturated top edge is clean (the display above it is unsaturated),
        # so fill top minus box top is the fill's own vertical offset.
        div = [b for b in bs if b[0] == '÷']
        if div:
            name, x, y, w, h = div[0]
            data = img.load()
            x0, x1 = int(x * K + ox + 10), int((x + w) * K + ox - 10)
            top = None
            for py in range(int(y * K + oy - 20), int(y * K + oy + 40)):
                if any(sat(data[px, py]) > 60 for px in range(x0, x1)):
                    top = py
                    break
            if top is not None:
                print(f'  fill top vs box top: {top - (y * K + oy):+.2f} px')

        # The display's big numeral, a bare Label on the display container:
        # its ink against its own StaticText box separates the renderer's
        # centring from the Button label chain.
        for line in open(txt, encoding='utf-8'):
            parts = line.rstrip('\n').split(' ')
            if len(parts) >= 7 and parts[1] == 'StaticText' and ' '.join(parts[6:]) == '0':
                x, y, w, h = (float(p) for p in parts[2:6])
                m = measure(img, x, y, w, h, ox, oy)
                if m:
                    print(f'  display 0: ink vs StaticText box  dx {m[0]:+.2f}  dy {m[1]:+.2f}  (box {w:.1f}x{h:.1f} dp)')
                break
        tot = n = 0.0
        for name, x, y, w, h in bs:
            if name not in KEYS or w < 50:
                continue
            m = measure(img, x, y, w, h, ox, oy)
            if m is None:
                print(f'  {name:3s}  no ink')
                continue
            dx, dy = m
            tot += dy
            n += 1
            print(f'  {name:3s}  dx {dx:+6.2f}  dy {dy:+6.2f}  (shot px, ~1 px per dp)')
        if n:
            print(f'  mean dy {tot / n:+6.2f} over {int(n)} keys')


if __name__ == '__main__':
    main()
