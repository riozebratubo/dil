#!/usr/bin/env python3
"""Measures v7 stage 5's shapes in a device screenshot.

The demo page draws three horizontal bars with the three cap styles, three
chevrons with the three join styles, and a progress ring. All of them are
written in dp in ui/main_screen.dil, so what they should come to in device
pixels is arithmetic, and this reads what they actually came to.

    python tests/runtime-visuals/shape-measure.py build/v7-s5c.png --caps 0,1880,1080,2010                                          --ring 0,1560,400,1790 [--scale 2.75]

The two regions are needed because the colours the shapes are drawn in are the
page's palette and appear elsewhere on it -- the same violet is on the buttons,
the same amber in the gradient. Where a row of shapes ends up depends on how far
the page was scrolled, so it is given rather than guessed; the screenshot says.

A run of pixels is counted where the colour is close to the stroke's, so the
anti-aliased fringe at each end is split between "in" and "out" the way the eye
splits it: a pixel counts when it is at least half way to the stroke colour.
"""
import sys

from PIL import Image

# What the .dil says, in dp.
CAP_LEN     = 50.0    # 214 -> 264
CAP_WIDTH   = 10.0
CAP_YS      = (18.0, 34.0, 50.0)
CAP_X0      = 214.0
CAP_COLOR   = (0xF0, 0xC0, 0x5A)

JOIN_WIDTH  = 12.0
JOIN_COLOR  = (0x2B, 0xD6, 0xC0)

RING_WIDTH  = 10.0
RING_COLOR  = (0x7A, 0x5A, 0xF0)
TRACK_COLOR = (0x2A, 0x2A, 0x34)


def close(px, want, tol=60):
    return all(abs(px[i] - want[i]) <= tol for i in range(3))


def half_way(px, want, bg):
    """At least half way from the background to the wanted colour."""
    num = den = 0
    for i in range(3):
        num += abs(px[i] - bg[i])
        den += abs(want[i] - bg[i])
    return den > 0 and num * 2 >= den


def run_at(im, y, x0, x1, want, bg):
    """The longest run of pixels along a row that reads as `want`."""
    px = im.load()
    best = (0, 0, 0)   # length, from, to
    cur = None
    for x in range(x0, x1):
        if half_way(px[x, y], want, bg):
            if cur is None:
                cur = x
        else:
            if cur is not None:
                if x - cur > best[0]:
                    best = (x - cur, cur, x)
                cur = None
    if cur is not None and x1 - cur > best[0]:
        best = (x1 - cur, cur, x1)
    return best


def run_down(im, x, y0, y1, want, bg):
    px = im.load()
    best = (0, 0, 0)
    cur = None
    for y in range(y0, y1):
        if half_way(px[x, y], want, bg):
            if cur is None:
                cur = y
        else:
            if cur is not None:
                if y - cur > best[0]:
                    best = (y - cur, cur, y)
                cur = None
    if cur is not None and y1 - cur > best[0]:
        best = (y1 - cur, cur, y1)
    return best


def first_run_at(im, y, x0, x1, want, bg, least=3):
    """The leftmost run of at least `least` pixels along a row."""
    px = im.load()
    cur = None
    for x in range(x0, x1):
        if half_way(px[x, y], want, bg):
            if cur is None:
                cur = x
        elif cur is not None:
            if x - cur >= least:
                return (x - cur, cur, x)
            cur = None
    if cur is not None and x1 - cur >= least:
        return (x1 - cur, cur, x1)
    return (0, 0, 0)


def find_band(im, want, bg, x0, x1, y0, y1, min_run):
    """Rows that hold a run of at least `min_run` of the wanted colour."""
    rows = []
    for y in range(y0, y1):
        n, a, b = run_at(im, y, x0, x1, want, bg)
        if n >= min_run:
            rows.append((y, n, a, b))
    return rows


def group(rows, gap=3):
    """Consecutive rows, split where there is a gap."""
    out = []
    for r in rows:
        if out and r[0] - out[-1][-1][0] <= gap:
            out[-1].append(r)
        else:
            out.append([r])
    return out


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    path = sys.argv[1]
    scale = 2.75
    if '--scale' in sys.argv:
        scale = float(sys.argv[sys.argv.index('--scale') + 1])

    def region(flag):
        if flag not in sys.argv:
            return None
        return [int(v) for v in sys.argv[sys.argv.index(flag) + 1].split(',')]

    caps_box = region('--caps')
    ring_box = region('--ring')

    im = Image.open(path).convert('RGB')
    w, h = im.size
    bg = (0x10, 0x12, 0x1a)   # the page behind the shapes
    print(f'{path}: {w} x {h}, scale {scale:.4f} px/dp')

    fails = 0

    def report(what, got_px, want_dp, tol_dp=0.6):
        nonlocal fails
        got_dp = got_px / scale
        ok = abs(got_dp - want_dp) <= tol_dp
        if not ok:
            fails += 1
        print(f'  {"ok  " if ok else "FAIL"} {what:<34} {got_px:6.1f} px = '
              f'{got_dp:6.2f} dp   want {want_dp:6.2f}')

    # ---- the three caps ----------------------------------------------------
    # Three bars, 16 dp apart, all the same colour. Found by their runs rather
    # than by arithmetic from the page's top, which scrolling has moved.
    cx0, cy0, cx1, cy1 = caps_box or (0, 0, w, h)
    rows = find_band(im, CAP_COLOR, bg, cx0, cx1, cy0, cy1, int(CAP_LEN * scale * 0.8))
    bars = group(rows)
    bars = [b for b in bars if len(b) >= int(CAP_WIDTH * scale * 0.5)]
    print(f'  found {len(bars)} cap bar(s)')
    if len(bars) == 3:
        names = ('flat cap', 'square cap', 'round cap')
        wants = (CAP_LEN, CAP_LEN + CAP_WIDTH, CAP_LEN + CAP_WIDTH)
        for name, want, b in zip(names, wants, bars):
            # The widest row: the middle of a round cap, the whole of a flat one.
            widest = max(b, key=lambda r: r[1])
            report(f'{name} length', widest[1], want)
            # How tall the bar is, measured up its middle.
            mid_x = (widest[2] + widest[3]) // 2
            n, _, _ = run_down(im, mid_x, b[0][0] - 20, b[-1][0] + 20, CAP_COLOR, bg)
            report(f'{name} stroke width', n, CAP_WIDTH)

        # A round cap is round: at the very end it is much narrower than in the
        # middle, where a square cap is just as wide.
        for name, b in (('square cap', bars[1]), ('round cap', bars[2])):
            widest = max(b, key=lambda r: r[1])
            near_end = widest[2] + 2
            n, _, _ = run_down(im, near_end, b[0][0] - 20, b[-1][0] + 20, CAP_COLOR, bg)
            print(f'       {name} height 2 px in from its end: {n} px')
    else:
        fails += 1

    # ---- the ring ----------------------------------------------------------
    # Measured across the track at the left of the ring, where the sweep never
    # reaches at the percentages the clock produces early on.
    rx0, ry0, rx1, ry1 = ring_box or (0, 0, w, h)
    rows = find_band(im, RING_COLOR, bg, rx0, rx1, ry0, ry1, 4)
    if rows:
        ring_top, ring_bot = rows[0][0], rows[-1][0]
        print(f'  ring sweep spans rows {ring_top}..{ring_bot}')
        # Across the ring's left wall, halfway down it: the leftmost run, since
        # a row through the middle crosses the far wall as well. At the
        # percentages the clock produces the sweep has not reached this side, so
        # what is measured is the track alone.
        mid_y = (ring_top + ring_bot) // 2
        n, a, b = first_run_at(im, mid_y, rx0, rx1, TRACK_COLOR, bg)
        report('ring track width', n, RING_WIDTH, 1.2)
        print(f'       left wall at rows {mid_y}: x {a}..{b}')
    else:
        fails += 1

    print()
    print('all measurements within tolerance' if fails == 0
          else f'{fails} measurement(s) outside tolerance')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
