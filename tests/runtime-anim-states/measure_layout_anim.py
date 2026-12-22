#!/usr/bin/env python3
"""Measures v8 stage 4's layout page in the preview, frame by frame.

    python tests/runtime-anim-states/measure_layout_anim.py [--no-shots]

Each shot is its own preview run at --frame-time 16ms on page 6 with one tap
(device px, zoom 0.371):
    Add        102,1466   a fourth copy drops into the row: y from -30 dp along
                          OutBack and opacity from 0, 450 ms
    Hide lead  280,1466   the lead square goes; the copies slide 44 dp left along
                          OutCubic, 450 ms
    Across     480,1466   the puck's anchor swaps to the right edge along
                          OutCubic, 600 ms; the coin crosses from one slot to the
                          other along InOutQuad, 600 ms, held by the card meanwhile
                          so it is painted over the far slot
Each run's first frame is fitted; every measurement is compared with the
model. A second tap on Across (Back) is checked the same way, and the board
after going across and back is compared with the board before, pixel for pixel.
Shots go to build/v8-shots/s4-*.bmp.
"""
import os
import subprocess
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DIR = os.path.join(ROOT, "build", "v8-shots")
SCALE = 1.0434

BG = (0x1c, 0x1c, 0x24)
BLUE = (0x5a, 0x9a, 0xe0)
GREEN = (0x5a, 0xe0, 0xa0)
PUCK = (0xf0, 0x8a, 0x3c)
COIN = (0xc0, 0x5a, 0xe0)
SLOT = (0x2a, 0x2a, 0x34)

# A scripted tap takes 12 frames, press in the 2nd and release in the 6th, the
# first one starting 16 frames in. Going back waits four taps on nothing in
# between, so the crossing is over first: its release is in frame 82.
TAPS = {"add": ["102,1466"], "lead": ["280,1466"], "across": ["480,1466"],
        "back": ["480,1466"] + ["200,2150"] * 4 + ["480,1466"]}
ADD = [17, 18, 20, 22, 24, 26, 28, 30, 33, 36, 40, 44, 50]
LEAD = [17, 18, 20, 22, 24, 26, 28, 31, 34, 38, 44, 50]
ACROSS = [17, 18, 20, 23, 26, 29, 32, 35, 38, 42, 46, 52, 60]
BACK_AT = 82     # the release of the second tap on Across
BACK = [f for f in range(BACK_AT - 6, BACK_AT + 60, 4)]
BEFORE, AFTER = 12, 170


def shot_path(name, n):
    return os.path.join(DIR, f"s4-{name}-f{n}.bmp")


def take(name, n, gap=None):
    cmd = ["powershell", "-NoProfile", "-File", os.path.join(ROOT, "tools", "preview.ps1"),
           "-NoBuild", "--zoom", "0.371", "--no-panel", "--frame-time", "16ms", "--set", "page=6"]
    for t in TAPS[name]:
        cmd += ["--tap", t]
    cmd += ["--frames", str(n), "--shot", shot_path(name, n)]
    subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True)


def dist(a, b):
    return sum(abs(x - y) for x, y in zip(a, b))


def cards(px, size):
    """(left, top) of the two cards, found down the column x = 25 from y 240."""
    out = []
    y, x = 240, 25
    while y < size[1] - 1 and len(out) < 2:
        if dist(px[x, y], BG) <= 2 and dist(px[x, y - 1], BG) > 2:
            left = x
            mid = int(y + 20 * SCALE)   # below the rounded corner
            while dist(px[left - 1, mid], BG) <= 2:
                left -= 1
            out.append((left, y))
            while y < size[1] - 1 and dist(px[x, y], BG) <= 2:
                y += 1
        y += 1
    return out


def blob(px, x0, y0, x1, y1, colour, tol=40):
    """Centroid, left, top and the mean colour of what is near `colour`."""
    sx = sy = n = 0
    left = top = None
    acc = [0, 0, 0]
    for y in range(int(y0), int(y1)):
        for x in range(int(x0), int(x1)):
            p = px[x, y]
            if dist(p, colour) <= tol:
                sx += x + 0.5
                sy += y + 0.5
                n += 1
                left = x if left is None or x < left else left
                top = y if top is None or y < top else top
                for i in range(3):
                    acc[i] += p[i]
    if not n:
        return None
    return sx / n, sy / n, left, top, tuple(a / n for a in acc)


def edge_left(px, y, x_from, x_to, colour):
    """The fractional left edge of `colour` along row y, scanning right."""
    full = max(dist(colour, BG), 1)
    for x in range(int(x_from), int(x_to)):
        if dist(px[x, y], colour) <= 12:
            cov = min(dist(px[x - 1, y], BG) / full, 1.0)
            return x - cov
    return None


def out_back(t, s=1.70158):
    t -= 1
    return t * t * ((s + 1) * t + s) + 1


def out_cubic(t):
    t -= 1
    return t * t * t + 1


def in_out_quad(t):
    return 2 * t * t if t < 0.5 else 1 - (-2 * t + 2) ** 2 / 2


def clamp(v):
    return min(max(v, 0.0), 1.0)


def fit(samples, model, lo, hi):
    best = None
    for tenth in range(lo * 10, hi * 10):
        f0 = tenth / 10
        err = max(abs(v - model((n - f0) * 16)) for n, v in samples)
        if best is None or err < best[1]:
            best = (f0, err)
    return best


def main():
    os.makedirs(DIR, exist_ok=True)
    runs = [("add", ADD), ("lead", LEAD), ("across", ACROSS + [BEFORE]), ("back", BACK + [AFTER])]
    if "--no-shots" not in sys.argv:
        for name, frames in runs:
            for n in frames:
                take(name, n)
            print(f"shots: {name}", flush=True)

    ok = True

    # ---- Add: the fourth copy drops in and fades in --------------------------------------
    ys, alphas = [], []
    for n in ADD:
        im = Image.open(shot_path("add", n)).convert("RGB")
        px = im.load()
        (cl, ct), _ = cards(px, im.size)
        col = cl + (12 + 4 * 44 + 18) * SCALE        # the new copy's middle column
        # Its top edge: the first row from the card's top where it shows.
        top = None
        for y in range(int(ct - 40 * SCALE), int(ct + 90 * SCALE)):
            p = px[int(col), y]
            if dist(p, BG) > 12 and dist(p, (0x12, 0x12, 0x14)) > 12 and p[1] > p[0] + 20:
                top = y
                break
        if top is None:
            continue
        mid = px[int(col), int(top + 18 * SCALE)]
        a = (mid[1] - BG[1]) / (GREEN[1] - BG[1])
        # The edge row is partly covered: how much, against the square's own
        # colour at this opacity.
        cov = min(dist(px[int(col), top], BG) / max(dist(mid, BG), 1), 1.0)
        ys.append((n, (top + 1 - cov - ct) / SCALE - 40))
        alphas.append((n, a))
    f0, err_y = fit(ys, lambda ms: -30 + 30 * out_back(clamp(ms / 450)), 0, 40)
    err_a = max(abs(a - clamp((n - f0) * 16 / 450)) for n, a in alphas)
    print(f"add: first frame {f0:.1f}; y within {err_y:.2f} dp of OutBack from -30 "
          f"(peak {max(v for _, v in ys):.2f}), opacity within {err_a:.3f}")
    for (n, y), (_, a) in zip(ys, alphas):
        t = (n - f0) * 16
        print(f"   f{n:3d} {t:6.1f} ms  y {y:7.2f} (model {-30 + 30 * out_back(clamp(t / 450)):7.2f})"
              f"  opacity {a:5.3f} (model {clamp(t / 450):5.3f})")
    ok &= err_y < 1.2 and err_a < 0.03

    # ---- Hide lead: the copies slide left ----------------------------------------------------
    xs = []
    for n in LEAD:
        im = Image.open(shot_path("lead", n)).convert("RGB")
        px = im.load()
        (cl, ct), _ = cards(px, im.size)
        row = int(ct + (40 + 18) * SCALE)
        e = edge_left(px, row, cl + 2, cl + 150 * SCALE, BLUE)
        if e is not None:
            xs.append((n, (e - cl) / SCALE - 12))
    f1, err_x = fit(xs, lambda ms: 44 - 44 * out_cubic(clamp(ms / 450)), 0, 40)
    print(f"hide lead: first frame {f1:.1f}; the first copy within {err_x:.2f} dp of OutCubic, 44 -> 0")
    for n, x in xs:
        t = (n - f1) * 16
        print(f"   f{n:3d} {t:6.1f} ms  x {x:7.2f} (model {44 - 44 * out_cubic(clamp(t / 450)):7.2f})")
    ok &= err_x < 0.6

    # ---- Across: the puck and the coin ---------------------------------------------------------
    def board(name, n):
        im = Image.open(shot_path(name, n)).convert("RGB")
        px = im.load()
        _, (bl, bt) = cards(px, im.size)
        width = (im.size[0] - 2 * bl) / SCALE
        puck = blob(px, bl, bt, im.size[0] - bl, bt + 45 * SCALE, PUCK)
        coin = blob(px, bl, bt + 50 * SCALE, im.size[0] - bl, bt + 130 * SCALE, COIN)
        return im, px, bl, bt, width, puck, coin

    pucks, coins, over = [], [], False
    width = 0
    for n in ACROSS:
        im, px, bl, bt, width, puck, coin = board("across", n)
        if puck:
            pucks.append((n, (puck[0] - bl) / SCALE - 14))
        if coin:
            coins.append((n, (coin[0] - bl) / SCALE - 16, (coin[1] - bt) / SCALE - 16))
            # Over the far slot: the coin's colour where the slot is.
            cx = (coin[0] - bl) / SCALE
            if 240 <= cx - 16 <= 290:
                over = True
    right = width - 12 - 28
    f2, err_p = fit(pucks, lambda ms: 12 + (right - 12) * out_cubic(clamp(ms / 600)), 0, 40)
    f3, err_c = fit([(n, x) for n, x, _ in coins], lambda ms: 28 + (256 - 28) * in_out_quad(clamp(ms / 600)), 0, 40)
    # It does not move up or down: how far its y spreads. (The card's top is
    # found inside its rounded corner, which puts every y a little low.)
    err_cy = max(y for _, _, y in coins) - min(y for _, _, y in coins)
    print(f"across: puck from 12 to {right:.1f} dp, first frame {f2:.1f}, within {err_p:.2f} dp of OutCubic")
    print(f"        coin from 28 to 256 dp, first frame {f3:.1f}, within {err_c:.2f} dp of InOutQuad; "
          f"its y spreads {err_cy:.2f} dp; painted over the far slot: {over}")
    for n, x, y in coins:
        t = (n - f3) * 16
        print(f"   f{n:3d} {t:6.1f} ms  coin x {x:7.2f} (model {28 + 228 * in_out_quad(clamp(t / 600)):7.2f})")
    ok &= err_p < 0.8 and err_c < 0.8 and abs(f2 - f3) < 0.05 and err_cy < 0.3 and over

    # ---- Back, and the board as it was ------------------------------------------------------------
    pucks_b, coins_b = [], []
    for n in BACK:
        im, px, bl, bt, width, puck, coin = board("back", n)
        if puck:
            pucks_b.append((n, (puck[0] - bl) / SCALE - 14))
        if coin:
            coins_b.append((n, (coin[0] - bl) / SCALE - 16))
    # "*" to "*" is never reversed: back is the same transition, forwards.
    f4, err_pb = fit(pucks_b, lambda ms: right + (12 - right) * out_cubic(clamp(ms / 600)),
                     BACK_AT - 20, BACK_AT + 20)
    f5, err_cb = fit(coins_b, lambda ms: 256 + (28 - 256) * in_out_quad(clamp(ms / 600)), BACK_AT - 20, BACK_AT + 20)
    print(f"back: puck first frame {f4:.1f}, within {err_pb:.2f} dp; coin first frame {f5:.1f}, "
          f"within {err_cb:.2f} dp")
    ok &= err_pb < 0.8 and err_cb < 0.8

    a_im, _, al, at, _, _, _ = board("across", BEFORE)
    b_im, _, bl2, bt2, _, _, _ = board("back", AFTER)
    box_a = a_im.crop((al, at, a_im.size[0] - al, int(at + 132 * SCALE)))
    box_b = b_im.crop((bl2, bt2, b_im.size[0] - bl2, int(bt2 + 132 * SCALE)))
    same = box_a.size == box_b.size and box_a.tobytes() == box_b.tobytes()
    print(f"the board before going across and after coming back: {'identical' if same else 'DIFFERENT'} "
          f"({box_a.size[0]}x{box_a.size[1]} px)")
    ok &= same

    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
