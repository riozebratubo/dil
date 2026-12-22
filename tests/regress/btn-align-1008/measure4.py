"""measure2's a11y-calibrated ink measurement, on the 1:1 landscape shots
(land-<variant>.png/.txt, --device 2 --landscape --zoom 1): K = 2.0 device px
per dp, no resampling blur.

    python tests/regress/btn-align-1008/measure4.py material2 material
"""
import os
import sys

from PIL import Image

SHOTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'build', 'calctheme-shots')
K = 2.0
MARGIN_DP = 5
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
            out.append((' '.join(parts[6:]),
                        float(parts[2]), float(parts[3]), float(parts[4]), float(parts[5])))
    return out


def calibrate(img, eq):
    data = img.load()
    sx1 = sy1 = -1
    # Clear of the preview's own side panel at the window's right edge.
    for py in range(int(img.height * 0.2), img.height):
        for px in range(int(img.width * 0.5), img.width - 80):
            if sat(data[px, py]) > 45:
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
    fills = {}
    for px in range(x0, x1):
        v = lum(data[px, y0])
        fills[v] = fills.get(v, 0) + 1
    fill = max(fills, key=fills.get)
    ix0 = iy0 = 10 ** 9
    ix1 = iy1 = -1
    for py in range(y0, y1):
        for px in range(x0, x1):
            if abs(lum(data[px, py]) - fill) > 90:
                ix0, iy0 = min(ix0, px), min(iy0, py)
                ix1, iy1 = max(ix1, px), max(iy1, py)
    if ix1 < 0:
        return None
    bcx, bcy = (x + w / 2) * K + ox, (y + h / 2) * K + oy
    # The drawn pill against the stated box: its centre column's first and
    # last fill rows, approached from just outside the box.
    cx = int(bcx)
    bt, bb = int(y * K + oy), int((y + h) * K + oy)
    pt = next((py for py in range(bt - 10, bb) if abs(lum(data[cx, py]) - fill) <= 12), None)
    pb = next((py for py in range(bb + 10, bt, -1) if 0 <= py < img.height and abs(lum(data[cx, py]) - fill) <= 12), None)
    pill = f'pill y {pt - (y * K + oy):+.1f}..{pb + 1 - ((y + h) * K + oy):+.1f}' if pt is not None and pb is not None else 'pill ?'
    return ((ix0 + ix1 + 1) / 2 - bcx, (iy0 + iy1 + 1) / 2 - bcy, ix1 - ix0 + 1, iy1 - iy0 + 1, pill)


def main():
    for v in sys.argv[1:] or ['material2', 'material']:
        png = os.path.join(SHOTS, f'land-{v}.png')
        txt = os.path.join(SHOTS, f'land-{v}.txt')
        img = Image.open(png).convert('RGB')
        bs = boxes(txt)
        eq = [b for b in bs if b[0] == '=']
        if not eq:
            print(f'{v}: no = key')
            continue
        cal = calibrate(img, eq[0])
        if cal is None:
            print(f'{v}: no calibration')
            continue
        ox, oy = cal
        print(f'--- {v}  (offset {ox:+.1f},{oy:+.1f} device px; keys 2 px per dp)')
        tot = n = 0.0
        for name, x, y, w, h in bs:
            if name not in KEYS or w < 20:
                continue
            m = measure(img, x, y, w, h, ox, oy)
            if m is None:
                print(f'  {name:3s}  no ink')
                continue
            dx, dy, iw, ih, pill = m
            tot += dy
            n += 1
            print(f'  {name:3s}  dx {dx:+6.2f}  dy {dy:+6.2f}   ink {iw}x{ih}   {pill}  (device px)')
        if n:
            print(f'  mean dy {tot / n:+6.2f} device px = {tot / n / K:+.2f} dp over {int(n)} keys')


if __name__ == '__main__':
    main()

