#!/usr/bin/env python3
"""Measures v7 stage 6's layers and effects in a device screenshot.

The demo page draws a row of flat swatches whose colours are chosen so that
what each effect should come to is arithmetic rather than a matter of opinion,
and a pair of overlapping squares drawn once with a layer and once without.
This reads what actually came out.

    python tests/runtime-visuals/effect-measure.py build/v7-s6h.png \\
        --swatches 0,1540,1080,1660 --pairs 0,1080,700,1210 \\
        --shadow 0,1230,420,1520 --orient 0,1540,1080,1660 --scale 2.75

Both regions are given rather than guessed: where a row lands depends on how
far the page was scrolled, and the screenshot says.

The swatch row, left to right, from ui/main_screen.dil:

    colorize   #808080 tinted #2bd6c0 at 1   -> #2bd6c0
    brightness #808080 towards white by 0.4  -> #b3b3b3
    contrast   #666666 at 0.5                -> #4d4d4d
    contrast   #999999 at 0.5                -> #b3b3b3
    shader     #f0c05a, u0 = 0.5             -> #78c02d

The pairs are an amber square and a teal one overlapping, both at opacity 0.5.
Without a layer each is half transparent on its own, so the overlap is a third
colour; with one the pair is half transparent together and the overlap is
simply the teal. That difference is what a layer is for.
"""
import sys

from PIL import Image

SWATCHES = [
    ('colorize',   (0x2B, 0xD6, 0xC0)),
    ('brightness', (0xB3, 0xB3, 0xB3)),
    ('contrast .4',(0x4D, 0x4D, 0x4D)),
    ('contrast .6',(0xB3, 0xB3, 0xB3)),
    ('shader',     (0x78, 0xC0, 0x2D)),
]

AMBER = (0xF0, 0xC0, 0x5A)
TEAL  = (0x2B, 0xD6, 0xC0)


def region(argv, flag):
    if flag not in argv:
        return None
    return [int(v) for v in argv[argv.index(flag) + 1].split(',')]


def runs_on_row(im, y, x0, x1, bg, least=20):
    """The runs of not-background along one row, as (from, to) pairs."""
    px = im.load()
    out = []
    cur = None
    for x in range(x0, x1):
        p = px[x, y]
        far = sum(abs(p[i] - bg[i]) for i in range(3)) > 40
        if far:
            if cur is None:
                cur = x
        elif cur is not None:
            if x - cur >= least:
                out.append((cur, x))
            cur = None
    if cur is not None and x1 - cur >= least:
        out.append((cur, x1))
    return out


def mean_of(im, x0, y0, x1, y1):
    px = im.load()
    n = 0
    acc = [0, 0, 0]
    for y in range(y0, y1):
        for x in range(x0, x1):
            p = px[x, y]
            for i in range(3):
                acc[i] += p[i]
            n += 1
    return tuple(a / n for a in acc) if n else (0.0, 0.0, 0.0)


def main():
    argv = sys.argv
    if len(argv) < 2:
        print(__doc__)
        return 2
    path = argv[1]
    im = Image.open(path).convert('RGB')
    w, h = im.size
    bg = (0x10, 0x12, 0x1a)
    print(f'{path}: {w} x {h}')

    fails = 0

    def report(what, got, want, tol=10):
        nonlocal fails
        d = max(abs(got[i] - want[i]) for i in range(3))
        ok = d <= tol
        if not ok:
            fails += 1
        print('  {} {:<14} got #{:02x}{:02x}{:02x}  want #{:02x}{:02x}{:02x}  worst {:.0f}'
              .format('ok  ' if ok else 'FAIL', what,
                      int(got[0] + .5), int(got[1] + .5), int(got[2] + .5),
                      want[0], want[1], want[2], d))

    # ---- turned layers ------------------------------------------------------
    #
    # Three cards turned 20 degrees, 176 dp apart: plain, with a layer, and with
    # a layer and a clipped child wider than the card. The first two are laid
    # one over the other; the third's clipped child must stay inside the turned
    # rectangle the card covers.
    tr = region(argv, '--turned')
    if tr:
        import math
        scale = 2.75
        if '--scale' in argv:
            scale = float(argv[argv.index('--scale') + 1])
        x0, y0, x1, y1 = tr
        px = im.load()
        purple = (0x7a, 0x5a, 0xf0)
        amber  = (0xf0, 0xc0, 0x5a)
        step   = int(round(176 * scale))

        def near(p, c, tol=48):
            return max(abs(p[i] - c[i]) for i in range(3)) <= tol

        # Plain against layered, pixel for pixel.
        n = diff = big = 0
        for y in range(y0, y1):
            for x in range(x0, x0 + step):
                if x + step >= im.size[0]:
                    continue
                a = px[x, y]
                b = px[x + step, y]
                if a == bg and b == bg:
                    continue
                n += 1
                d = max(abs(a[i] - b[i]) for i in range(3))
                diff += d
                if d > 48:
                    big += 1
        mean = diff / n if n else 0.0
        frac = big / n if n else 1.0
        print(f'  turned card, plain vs layer: {n} pixels, mean difference {mean:.2f}, '
              f'{100 * frac:.2f}% differ by more than 48')
        if n > 1000 and mean <= 6.0 and frac <= 0.03:
            print('  ok   a turned layer looks like the turned card')
        else:
            fails += 1
            print('  FAIL a turned layer does not look like the turned card')

    cl = region(argv, '--clipped')
    if tr and cl:
        # The clipped child, in a row of its own: every amber pixel inside the
        # turned rectangle the card covers.
        cx0, cy0, cx1, cy1 = cl
        pts = [(x, y) for y in range(cy0, cy1) for x in range(cx0, cx1)
               if near(px[x, y], purple) or near(px[x, y], amber)]
        amb = [(x, y) for (x, y) in pts if near(px[x, y], amber)]
        if pts and amb:
            mx = sum(p[0] for p in pts) / len(pts)
            my = sum(p[1] for p in pts) / len(pts)
            a = math.radians(-20.0)
            ca, sa = math.cos(a), math.sin(a)
            hw, hh = 50 * scale + 1.5, 30 * scale + 1.5
            outside = 0
            reach = 0.0
            for (x, y) in amb:
                dx, dy = x - mx, y - my
                lx = dx * ca - dy * sa
                ly = dx * sa + dy * ca
                if abs(lx) > hw or abs(ly) > hh:
                    outside += 1
                reach = max(reach, abs(lx))
            print(f'  clipped child: {len(amb)} amber pixels, {outside} outside the turned '
                  f'card; it reaches {reach / scale:.1f} dp from the centre of a card '
                  f'50 dp wide each way')
            if outside == 0 and reach / scale >= 47.0:
                print('  ok   the child is clipped along the turned edges')
            else:
                fails += 1
                print('  FAIL the child is not clipped along the turned edges')
        else:
            fails += 1
            print('  FAIL no clipped card found')

    # ---- which way up ------------------------------------------------------
    #
    # Five tiles, amber across the top quarter and teal below, each through a
    # layer path that should change nothing. A tile drawn back upside down has
    # its amber at the bottom instead.
    ori = region(argv, '--orient')
    if ori:
        x0, y0, x1, y1 = ori
        names = ('plain', 'blur 0', 'shadow', 'colorize 0', 'shader')
        mid = (y0 + y1) // 2
        runs = runs_on_row(im, mid, x0, x1, bg)
        print(f'  found {len(runs)} orientation tile(s) on row {mid}')
        if len(runs) == len(names):
            for name, (a, b) in zip(names, runs):
                # The tile's own extent, down its middle column.
                cx = (a + b) // 2
                px = im.load()
                ys = [y for y in range(y0, y1)
                      if sum(abs(px[cx, y][i] - bg[i]) for i in range(3)) > 40]
                top, bot = ys[0], ys[-1]
                band = max(2, (bot - top) // 10)
                t = mean_of(im, a + 4, top + 1, b - 4, top + 1 + band)
                u = mean_of(im, a + 4, bot - band, b - 4, bot)
                ok = (max(abs(t[i] - AMBER[i]) for i in range(3)) <= 20 and
                      max(abs(u[i] - TEAL[i]) for i in range(3)) <= 20)
                if not ok:
                    fails += 1
                print('  {} {:<14} top #{:02x}{:02x}{:02x}  bottom #{:02x}{:02x}{:02x}'
                      .format('ok  ' if ok else 'FAIL', name,
                              int(t[0]), int(t[1]), int(t[2]),
                              int(u[0]), int(u[1]), int(u[2])))
        else:
            fails += 1

    # ---- the swatches ------------------------------------------------------
    sw = region(argv, '--swatches')
    if sw:
        x0, y0, x1, y1 = sw
        mid = (y0 + y1) // 2
        runs = runs_on_row(im, mid, x0, x1, bg)
        print(f'  found {len(runs)} swatch(es) on row {mid}')
        if len(runs) == len(SWATCHES):
            for (name, want), (a, b) in zip(SWATCHES, runs):
                # The middle of the swatch, away from its edges.
                pad = max(3, (b - a) // 6)
                got = mean_of(im, a + pad, y0 + 8, b - pad, y1 - 8)
                report(name, got, want)
        else:
            fails += 1

    # ---- group opacity -----------------------------------------------------
    pr = region(argv, '--pairs')
    if pr:
        x0, y0, x1, y1 = pr
        mid = (y0 + y1) // 2
        runs = runs_on_row(im, mid, x0, x1, bg, least=30)
        print(f'  found {len(runs)} pair group(s) on row {mid}')
        if len(runs) >= 2:
            # Each group is amber | (overlap) | teal. The one without a layer
            # has three bands; the one with has two.
            for label, (a, b) in (('no layer', runs[0]), ('layer', runs[1])):
                n = b - a
                left  = mean_of(im, a + 4,  y0 + 6, a + n // 6, y1 - 6)
                right = mean_of(im, b - n // 6, y0 + 6, b - 4, y1 - 6)
                mid_c = mean_of(im, a + n // 2 - 4, y0 + 6, a + n // 2 + 4, y1 - 6)
                print('       {:<9} left #{:02x}{:02x}{:02x}  middle #{:02x}{:02x}{:02x}  '
                      'right #{:02x}{:02x}{:02x}'
                      .format(label,
                              int(left[0]), int(left[1]), int(left[2]),
                              int(mid_c[0]), int(mid_c[1]), int(mid_c[2]),
                              int(right[0]), int(right[1]), int(right[2])))

            # Without a layer the middle is neither end; with one it is the
            # right-hand colour, because the teal square is simply on top.
            a, b = runs[0]
            n = b - a
            plain_mid = mean_of(im, a + n // 2 - 4, y0 + 6, a + n // 2 + 4, y1 - 6)
            plain_r   = mean_of(im, b - n // 6, y0 + 6, b - 4, y1 - 6)

            a, b = runs[1]
            n = b - a
            lay_mid = mean_of(im, a + n // 2 - 4, y0 + 6, a + n // 2 + 4, y1 - 6)
            lay_r   = mean_of(im, b - n // 6, y0 + 6, b - 4, y1 - 6)

            d_plain = max(abs(plain_mid[i] - plain_r[i]) for i in range(3))
            d_lay   = max(abs(lay_mid[i] - lay_r[i]) for i in range(3))
            print(f'       overlap vs the square beside it: no layer {d_plain:.0f}, '
                  f'layer {d_lay:.0f}')

            if d_plain > 25:
                print('  ok   without a layer the overlap is a third colour')
            else:
                fails += 1
                print('  FAIL without a layer the overlap should be a third colour')
            if d_lay <= 6:
                print('  ok   with one the overlap is simply the square on top')
            else:
                fails += 1
                print('  FAIL with a layer the overlap should be the square on top')

    # ---- the drop shadow ---------------------------------------------------
    #
    # The card is #2f7fd6 and its shadow #f0c05a at 0.8, 7 dp right and 8 dp
    # down of it, blurred by 7. A symmetric blur puts the half-way point of an
    # edge exactly where the edge was, whatever the radius -- so the shadow's
    # 50% contour is the card's outline moved by the offset, and that is what
    # is measured: on a row below the card, and on a column to its right.
    sh = region(argv, '--shadow')
    if sh:
        scale = 2.75
        if '--scale' in argv:
            scale = float(argv[argv.index('--scale') + 1])

        x0, y0, x1, y1 = sh
        px = im.load()
        card = (0x2f, 0x7f, 0xd6)

        # Fully covered, the shadow is amber at 0.8 over the page; the red
        # channel has the widest range between the two, so it measures coverage.
        full_r = 0x10 + (0xf0 - 0x10) * 0.8
        half_r = 0x10 + (full_r - 0x10) * 0.5

        def is_card(p):
            return max(abs(p[i] - card[i]) for i in range(3)) <= 40

        rows = [y for y in range(y0, y1) if any(is_card(px[x, y]) for x in range(x0, x1, 3))]
        cols = [x for x in range(x0, x1) if any(is_card(px[x, y]) for y in range(y0, y1, 3))]
        if rows and cols:
            card_t, card_b = rows[0], rows[-1]
            card_l, card_r = cols[0], cols[-1]
            print(f'  card spans x {card_l}..{card_r}, y {card_t}..{card_b}')

            # Along the card's middle row and middle column, outwards from its
            # edge. There the shadow is fully covered in the other direction,
            # so its half-way point is the true edge; a row near the shadow's
            # own top or bottom would put it further in, as a corner does.
            ry = (card_t + card_b) // 2
            right = -1
            for x in range(card_r + 1, x1):
                if px[x, ry][0] >= half_r:
                    right = x
            cx = (card_l + card_r) // 2
            bottom = -1
            for y in range(card_b + 1, y1):
                if px[cx, y][0] >= half_r:
                    bottom = y

            dx = (right - card_r) / scale
            dy = (bottom - card_b) / scale
            print(f'       the shadow 50% edge is {dx:.2f} dp right of the card '
                  f'and {dy:.2f} dp below it; the offset is 7, 8')
            ok = abs(dx - 7.0) <= 1.5 and abs(dy - 8.0) <= 1.5
            if ok:
                print('  ok   the shadow falls where it was told to')
            else:
                fails += 1
                print('  FAIL the shadow does not fall where it was told to')

            # And it is blurred by what was asked. The shader's Gaussian has a
            # sigma of half the radius, so an edge falls from 90% to 10% over
            # 2 * 1.2816 * sigma = 1.28 * radius: 9.0 dp for a radius of 7.
            # Read from the card's edge outwards, so the card is not counted.
            lo_v = 0x10
            vals = [px[x, ry][0] for x in range(card_r + 1, x1)]
            ramp = sum(1 for v in vals
                       if lo_v + (full_r - lo_v) * 0.1 < v < lo_v + (full_r - lo_v) * 0.9)
            print(f'       the edge takes {ramp / scale:.2f} dp to fall from 90% to 10%; '
                  f'a Gaussian of radius 7 takes 8.97')
            if abs(ramp / scale - 8.97) <= 1.5:
                print('  ok   the shadow is blurred by the radius asked for')
            else:
                fails += 1
                print('  FAIL the shadow is not blurred by the radius asked for')
        else:
            fails += 1
            print('  FAIL no card found in the shadow region')

    print()
    print('all measurements within tolerance' if fails == 0
          else f'{fails} measurement(s) outside tolerance')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
