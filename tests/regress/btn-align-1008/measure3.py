"""Device-pixel-exact version: reads land-<variant>.png (the calculator in
landscape at --zoom 1, scale 2.0) and measures each simple-pad key's glyph
ink against the key's own drawn fill box -- found from the pixels with a
tight match, so no a11y mapping and no resampling blur is involved.

    python tests/regress/btn-align-1008/measure3.py material2 material
"""
import sys
import os

from PIL import Image

SHOTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'build', 'calctheme-shots')


def run(v):
    img = Image.open(os.path.join(SHOTS, f'land-{v}.png')).convert('RGB')
    d = img.load()
    w, h = img.size

    def lum(p):
        return (p[0] * 54 + p[1] * 183 + p[2] * 19) >> 8

    def near(a, b, t=10):
        return abs(a[0] - b[0]) <= t and abs(a[1] - b[1]) <= t and abs(a[2] - b[2]) <= t

    # Seeds: walk a grid over the right 40% of the screen (the simple pad in
    # landscape), flood a fill box from every seed whose colour repeats.
    print(f'--- {v}')
    seen = []
    for sy in range(140, h - 40, 60):
        for sx in range(int(w * 0.52), w - 120, 60):
            fill = d[sx, sy]
            if any(x0 <= sx < x1 and y0 <= sy < y1 for x0, y0, x1, y1 in seen):
                continue
            # the fill box: extend while the row/column keeps the colour
            x0 = sx
            while x0 > 0 and near(d[x0 - 1, sy], fill):
                x0 -= 1
            x1 = sx
            while x1 < w - 1 and near(d[x1 + 1, sy], fill):
                x1 += 1
            if x1 - x0 < 60:
                continue
            # The vertical extent on the pill's centre column, approached from
            # outside: the rounding is widest there, and the centred glyph
            # only interrupts the interior, not the edges.
            cx = (x0 + x1) // 2
            y0 = sy
            while y0 > 0 and near(d[cx, y0 - 1], fill):
                y0 -= 1
            while y0 > 0 and not near(d[cx, y0 - 1], fill) and sy - y0 < 160:
                probe = y0 - 1
                # walk further up only if fill reappears within the glyph's reach
                back = next((k for k in range(1, 40) if probe - k < 0 or near(d[cx, probe - k], fill)), None)
                if back is None or probe - back < 0:
                    break
                y0 = probe - back
                while y0 > 0 and near(d[cx, y0 - 1], fill):
                    y0 -= 1
            y1 = sy
            while y1 < h - 1 and near(d[cx, y1 + 1], fill):
                y1 += 1
            while y1 < h - 1 and not near(d[cx, y1 + 1], fill) and y1 - sy < 160:
                probe = y1 + 1
                ahead = next((k for k in range(1, 40) if probe + k >= h or near(d[cx, probe + k], fill)), None)
                if ahead is None or probe + ahead >= h:
                    break
                y1 = probe + ahead
                while y1 < h - 1 and near(d[cx, y1 + 1], fill):
                    y1 += 1
            bw, bh = x1 - x0 + 1, y1 - y0 + 1
            if not (60 < bw < 400 and 60 < bh < 300):
                continue
            seen.append((x0, y0, x1 + 1, y1 + 1))
            # the ink inside, clear of the edges
            ix0 = iy0 = 10 ** 9
            ix1 = iy1 = -1
            for y in range(y0 + 8, y1 - 7):
                for x in range(x0 + 8, x1 - 7):
                    if abs(lum(d[x, y]) - lum(fill)) > 90:
                        ix0, iy0 = min(ix0, x), min(iy0, y)
                        ix1, iy1 = max(ix1, x), max(iy1, y)
            if ix1 < 0:
                continue
            dx = (ix0 + ix1 + 1) / 2 - (x0 + x1 + 1) / 2
            dy = (iy0 + iy1 + 1) / 2 - (y0 + y1 + 1) / 2
            print(f'  key at {x0},{y0} {bw}x{bh}: ink {ix1-ix0+1}x{iy1-iy0+1}'
                  f'  off dx {dx:+5.1f}  dy {dy:+5.1f} device px (2/dp)')


for v in sys.argv[1:] or ['material2', 'material']:
    run(v)
