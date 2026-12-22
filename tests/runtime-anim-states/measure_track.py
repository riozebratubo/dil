#!/usr/bin/env python3
"""Measures the v8 page's easing track in timed preview shots and compares each
dot with the curve its NumberAnimation should follow.

    python tests/runtime-anim-states/measure_track.py [dir] [scale] [frames...]
    python tests/runtime-anim-states/measure_track.py single <scale> <shot.png>...

The shots come from
    tools\\preview.ps1 -NoBuild --zoom 0.371 --no-panel --frame-time 16ms \\
        --set page=5 --frames N --shot build\\v8-shots\\s1-fN.bmp
(or from the device, with `device` as the dir argument's prefix and the device
scale). Each dot is found by its colour; its centre is the coverage-weighted
centroid of the pixels near that colour, so the measurement is sub-pixel.

The red dot is linear: its two furthest-apart positions give where the track
starts and the frame the animation began on, and every other dot is compared
with its curve at the same moment.
"""
import math
import sys

from PIL import Image

TIMED  = not (len(sys.argv) > 1 and sys.argv[1] == "single")
DIR    = sys.argv[1] if TIMED and len(sys.argv) > 1 else "build/v8-shots/"
SCALE  = float(sys.argv[2]) if TIMED and len(sys.argv) > 2 else 1.0434
FRAMES = ([int(a) for a in sys.argv[3:]] if TIMED else []) or [8, 16, 24, 32, 40, 48, 56]
PREFIX = "s1-f"
MS_PER_FRAME = 16.0

DOTS = {
    "linear":    (0xe0, 0x5a, 0x5a),
    "InOutQuad": (0x5a, 0xe0, 0xa0),
    "OutBounce": (0x5a, 0x9a, 0xe0),
    "InOutBack": (0xe0, 0xc0, 0x5a),
    "Bezier":    (0xc0, 0x5a, 0xe0),
}
BG = (0x1c, 0x1c, 0x24)


def in_out_quad(t):
    t *= 2
    if t < 1:
        return t * t / 2
    t -= 1
    return -0.5 * (t * (t - 2) - 1)


def out_bounce(t, a=1.0):
    if t == 1.0:
        return 1.0
    if t < 4 / 11.0:
        return 7.5625 * t * t
    if t < 8 / 11.0:
        t -= 6 / 11.0
        return -a * (1 - (7.5625 * t * t + 0.75)) + 1
    if t < 10 / 11.0:
        t -= 9 / 11.0
        return -a * (1 - (7.5625 * t * t + 0.9375)) + 1
    t -= 21 / 22.0
    return -a * (1 - (7.5625 * t * t + 0.984375)) + 1


def in_out_back(t, o=1.2):
    if t <= 0 or t >= 1:
        return t
    s = o * 1.525
    t *= 2
    if t < 1:
        return 0.5 * (t * t * ((s + 1) * t - s))
    t -= 2
    return 0.5 * (t * t * ((s + 1) * t + s) + 2)


def bezier(u, x1=0.4, y1=0.0, x2=0.2, y2=1.0):
    bx = lambda t: 3 * x1 * t * (1 - t) ** 2 + 3 * x2 * t * t * (1 - t) + t ** 3
    by = lambda t: 3 * y1 * t * (1 - t) ** 2 + 3 * y2 * t * t * (1 - t) + t ** 3
    lo, hi = 0.0, 1.0
    for _ in range(80):
        mid = (lo + hi) / 2
        lo, hi = (mid, hi) if bx(mid) < u else (lo, mid)
    return by((lo + hi) / 2)


CURVES = {
    "linear":    (lambda t: t, 0.0),
    "InOutQuad": (in_out_quad, 0.0),
    "OutBounce": (out_bounce, 0.0),
    "InOutBack": (in_out_back, 30.0),
    "Bezier":    (bezier, 0.0),
}


def centres(path):
    im = Image.open(path).convert("RGB")
    w, h = im.size
    px = im.load()
    out = {}
    for name, col in DOTS.items():
        full = sum(abs(a - b) for a, b in zip(col, BG))
        sx = sw = 0.0
        ys = []
        for y in range(h):
            for x in range(w):
                p = px[x, y]
                d = sum(abs(a - b) for a, b in zip(p, col))
                if d > 60:
                    continue
                # How much of the dot's colour this pixel carries.
                cover = max(0.0, min(1.0, sum(abs(a - b) for a, b in zip(p, BG)) / full))
                sx += (x + 0.5) * cover
                sw += cover
                ys.append(y)
        out[name] = (sx / sw if sw else None, (min(ys) + max(ys)) / 2 if ys else None)
    return out


def track_left(im, row):
    """The track's left edge on `row`, in px, to a fraction of a pixel: the first
    run of track colour at least ten pixels long, with the antialiased pixel
    before it placing the edge inside that pixel."""
    p = im.load()
    near_bg = lambda x: sum(abs(a - b) for a, b in zip(p[x, row], BG)) <= 6
    left = next(x for x in range(2, im.size[0] - 10) if all(near_bg(x + i) for i in range(10)))
    outside, inside, edge = p[left - 2, row], p[left, row], p[left - 1, row]
    span = max(sum(abs(a - b) for a, b in zip(inside, outside)), 1)
    return left - sum(abs(a - b) for a, b in zip(edge, outside)) / span


def single(paths, scale):
    """Screenshots with no known time, as a phone takes them: the linear dot
    says how far through its second each shot is, and every other dot must be
    where its curve puts it at that moment."""
    worst = 0.0
    print("shot                       t   " + "  ".join(f"{n:>21}" for n in DOTS if n != "linear"))
    for path in paths:
        im = Image.open(path).convert("RGB")
        c = centres(path)
        x0 = track_left(im, int(c["linear"][1])) / scale
        t = (c["linear"][0] / scale - x0 - 10.0) / 240.0
        cells = []
        for name in DOTS:
            if name == "linear":
                continue
            got = c[name][0] / scale - x0 - 10.0
            fn, base = CURVES[name]
            want = base + 240.0 * fn(min(max(t, 0.0), 1.0))
            worst = max(worst, abs(got - want))
            cells.append(f"{got:7.2f} vs {want:7.2f} dp")
        print(f"{path[-24:]:>24}  {t:5.3f}   " + "  ".join(cells))
    print()
    print(f"worst difference {worst:.2f} dp at {scale} px/dp")


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "single":
        single(sys.argv[3:], float(sys.argv[2]))
        return
    data = {n: centres(f"{DIR}{PREFIX}{n}.bmp") for n in FRAMES}

    # Linear: x_dp = x0 + 240 * (frame - start) * 16 / 1000, from the first and
    # last frames.
    fa, fb = FRAMES[0], FRAMES[-1]
    xa = data[fa]["linear"][0] / SCALE
    xb = data[fb]["linear"][0] / SCALE
    speed = 240.0 * MS_PER_FRAME / 1000.0          # dp per frame
    slope = (xb - xa) / (fb - fa)
    # x = x0 + speed * (f - start): the slope is known, so every frame gives
    # x0 - speed * start, averaged here; x0 comes from the track's edge below.
    k = sum(data[f]["linear"][0] / SCALE - speed * f for f in FRAMES) / len(FRAMES)
    print(f"linear dot: measured slope {slope:.3f} dp/frame, expected {speed:.3f}")

    # Where x = 0 is on the track: the dot's centre is 10 dp right of its x.
    # Take the track's left edge from the shot: first column of the track
    # colour on the linear dot's row.
    im = Image.open(f"{DIR}{PREFIX}{fa}.bmp").convert("RGB")
    p = im.load()
    row = int(data[fa]["linear"][1])
    near_bg = lambda x: sum(abs(a - b) for a, b in zip(p[x, row], BG)) <= 6
    # The first run of track colour at least ten pixels long; the pixel before
    # it is the antialiased edge, and how much of the track it carries places
    # the edge inside it.
    left = next(x for x in range(1, im.size[0] - 10) if all(near_bg(x + i) for i in range(10)))
    outside, inside, edge = p[left - 2, row], p[left, row], p[left - 1, row]
    span = max(sum(abs(a - b) for a, b in zip(inside, outside)), 1)
    cover = sum(abs(a - b) for a, b in zip(edge, outside)) / span
    left = left - cover
    x0 = left / SCALE
    start = (x0 + 10.0 - k) / speed
    print(f"track left edge {left:.2f} px = {x0:.2f} dp; the animation began at frame {start:.2f}\n")

    worst = 0.0
    print("frame  " + "  ".join(f"{n:>21}" for n in DOTS))
    for f in FRAMES:
        t = (f - start) * MS_PER_FRAME / 1000.0
        cells = []
        for name in DOTS:
            cx = data[f][name][0]
            if cx is None:
                cells.append(f"{'missing':>21}")
                continue
            got = cx / SCALE - x0 - 10.0
            fn, base = CURVES[name]
            want = base + 240.0 * fn(min(max(t, 0.0), 1.0))
            worst = max(worst, abs(got - want))
            cells.append(f"{got:7.2f} vs {want:7.2f} dp")
        print(f"{f:5d}  " + "  ".join(cells))
    print(f"\nworst difference {worst:.2f} dp at {SCALE} px/dp")


if __name__ == "__main__":
    main()
