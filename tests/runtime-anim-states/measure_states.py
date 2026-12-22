#!/usr/bin/env python3
"""Measures v8 stage 3's shelf demo in the preview: a reversible transition run
forwards and back by the Round trip button.

    python tests/runtime-anim-states/measure_states.py [--no-shots]

Each shot is its own preview run:
    tools\\preview.ps1 -NoBuild --zoom 0.371 --no-panel --frame-time 16ms \\
        --set page=5 --scroll animScroll=1000 --tap 439,2415 --frames N \\
        --shot build\\v8-shots\\s3-fN.bmp
The tap lands on Round trip, whose SequentialAnimation sets `shelf.state` to
"wide", pauses 2000 ms and sets it back to "". With 16 ms frames:

forwards, from its first frame F0
    0-600 ms     slab width 60 -> 290 along InCubic; blue at opacity 0.5
    600-1000     colour blue -> red, linear
    1000-1400    opacity 0.5 -> 1, linear
backwards, from F1: the same sequence last to first. F1 is F0 + 124: the
pause ends 2000 ms (125 frames) after the frame Round trip was started in, but
its first ScriptAction, at 0 ms, runs in the frame after that -- the first one
a started animation ticks in, already 16 ms along.
    0-400        opacity 1 -> 0.5
    400-800      colour red -> blue
    800-1400     width 290 -> 60 along 1 - InCubic(1 - p)
The marker's anchor and the token's parent change at F0 and F1 with no
animation. F0 and F1 are fitted; every measurement is then compared with the
model. Finally the card before the tap and after the trip must be identical.
"""
import os
import subprocess
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DIR = os.path.join(ROOT, "build", "v8-shots")
SCALE = 1.0434
TAP = "439,2415"

BG = (0x1c, 0x1c, 0x24)
BLUE = (0x5a, 0x9a, 0xe0)
RED = (0xe0, 0x5a, 0x5a)
MARKER = (0xe0, 0xc0, 0x5a)
TOKEN = (0x5a, 0xe0, 0xa0)

BEFORE = 12
FORWARD = [22, 26, 30, 34, 38, 42, 46, 50, 54, 58, 62, 66, 70, 74, 78, 82, 86, 90, 94, 98, 102, 106]
MIDDLE = 130
BACKWARD = [148, 152, 156, 160, 164, 168, 172, 176, 180, 184, 188, 192, 196, 200, 204, 208,
            212, 216, 220, 224, 228, 232]
AFTER = 270
FRAMES = [BEFORE] + FORWARD + [MIDDLE] + BACKWARD + [AFTER]


def shot(n):
    return os.path.join(DIR, f"s3-f{n}.bmp")


def take(n):
    cmd = ["powershell", "-NoProfile", "-File", os.path.join(ROOT, "tools", "preview.ps1"),
           "-NoBuild", "--zoom", "0.371", "--no-panel", "--frame-time", "16ms",
           "--set", "page=5", "--scroll", "animScroll=1000", "--tap", TAP,
           "--frames", str(n), "--shot", shot(n)]
    subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True)


def dist(a, b):
    return sum(abs(x - y) for x, y in zip(a, b))


def card_box(px, size):
    """The shelf card: the last card on the page, found up the column x = 25."""
    x = 25
    y = size[1] - 1
    while y > 0 and dist(px[x, y], BG) > 2:
        y -= 1
    bottom = y
    while y > 0 and dist(px[x, y], BG) <= 2:
        y -= 1
    top = y + 1
    left = 25
    mid = (top + bottom) // 2
    while dist(px[left - 1, mid], BG) <= 2:
        left -= 1
    return left, top, bottom


class Shot:
    def __init__(self, n):
        im = Image.open(shot(n)).convert("RGB")
        self.im = im
        self.px = im.load()
        self.left, self.top, self.bottom = card_box(self.px, im.size)

    def dp(self, x, y):
        return self.left + x * SCALE, self.top + y * SCALE

    def slab(self):
        """(width in dp, inner colour) of the slab, along its middle row."""
        px = self.px
        x0, y = self.dp(30, 22)
        x0, y = int(x0), int(y)
        inner = px[x0, y]
        span = max(dist(inner, BG), 1)
        x = x0
        while dist(px[x + 1, y], inner) <= 6:
            x += 1
        right = x + 1 + dist(px[x + 1, y], BG) / span
        x = x0
        while dist(px[x - 1, y], inner) <= 6:
            x -= 1
        left = x - dist(px[x - 1, y], BG) / span
        return (right - left) / SCALE, inner

    def centre(self, colour, y0, y1):
        """Centre x, in dp from the card's left, of what is `colour` between y0 and y1 dp."""
        px = self.px
        sx = n = 0
        for y in range(int(self.dp(0, y0)[1]), int(self.dp(0, y1)[1])):
            for x in range(self.left, self.im.size[0] - 20):
                if dist(px[x, y], colour) <= 12:
                    sx += x + 0.5
                    n += 1
        return (sx / n - self.left) / SCALE if n else None

    def card(self):
        return self.im.crop((self.left, self.top, self.im.size[0] - self.left, self.bottom + 1))


def in_cubic(t):
    return t * t * t


def blend(c, a):
    return tuple(b * (1 - a) + v * a for b, v in zip(BG, c))


def mix(a, b, k):
    return tuple(x + (y - x) * k for x, y in zip(a, b))


def forward(ms):
    """(width, colour, opacity) `ms` into the forward run."""
    w = 60 + 230 * in_cubic(min(max(ms / 600, 0), 1))
    k = min(max((ms - 600) / 400, 0), 1)
    a = 0.5 + 0.5 * min(max((ms - 1000) / 400, 0), 1)
    return w, mix(BLUE, RED, k), a


def backward(ms):
    a = 1 - 0.5 * min(max(ms / 400, 0), 1)
    k = min(max((ms - 400) / 400, 0), 1)
    p = min(max((ms - 800) / 600, 0), 1)
    w = 290 + (60 - 290) * (1 - in_cubic(1 - p))
    return w, mix(RED, BLUE, k), a


def errors(model, data, f0):
    """Largest width error (dp) and colour error (per channel), from frame f0."""
    we = ce = 0.0
    for n, (w, inner) in data.items():
        mw, mc, ma = model((n - f0) * 16)
        we = max(we, abs(w - mw))
        want = blend(mc, ma)
        ce = max(ce, max(abs(x - y) for x, y in zip(inner, want)))
    return we, ce


def fit(model, data, lo, hi):
    best = None
    for tenth in range(lo * 10, hi * 10):
        f0 = tenth / 10
        we, ce = errors(model, data, f0)
        score = we + ce / 4
        if best is None or score < best[0]:
            best = (score, f0, we, ce)
    return best[1:]


def main():
    os.makedirs(DIR, exist_ok=True)
    if "--no-shots" not in sys.argv:
        for n in FRAMES:
            take(n)
            print(f"shot frame {n}", flush=True)

    shots = {n: Shot(n) for n in FRAMES}
    ok = True

    fwd = {n: shots[n].slab() for n in FORWARD}
    f0, we, ce = fit(forward, fwd, 0, 80)
    print(f"forwards: first frame {f0:.1f}; width within {we:.3f} dp, colour within {ce:.2f} of 255")
    for n in FORWARD:
        mw, mc, ma = forward((n - f0) * 16)
        w, inner = fwd[n]
        print(f"  f{n:3d} {(n - f0) * 16:7.1f} ms  width {w:7.2f} (model {mw:7.2f})  "
              f"pixel {inner} (model {tuple(round(v) for v in blend(mc, ma))})")
    ok &= we < 0.6 and ce < 2.5

    back_data = {n: shots[n].slab() for n in BACKWARD}
    f1, we, ce = fit(backward, back_data, 100, 200)
    print(f"backwards: first frame {f1:.1f} ({f1 - f0:.1f} after forwards); width within "
          f"{we:.3f} dp, colour within {ce:.2f} of 255")
    for n in BACKWARD:
        mw, mc, ma = backward((n - f1) * 16)
        w, inner = back_data[n]
        print(f"  f{n:3d} {(n - f1) * 16:7.1f} ms  width {w:7.2f} (model {mw:7.2f})  "
              f"pixel {inner} (model {tuple(round(v) for v in blend(mc, ma))})")
    ok &= we < 0.6 and ce < 2.5 and abs(f1 - f0 - 124) < 0.05

    # The marker and the token jump at each change.
    for n, want_m, want_t, what in [
        (BEFORE, 22, 42, "before"),
        (FORWARD[1], None, 268, "forwards"),
        (MIDDLE, None, 268, "wide"),
        (BACKWARD[1], 22, 42, "backwards"),
        (AFTER, 22, 42, "after"),
    ]:
        s = shots[n]
        m = s.centre(MARKER, 44, 68)
        t = s.centre(TOKEN, 76, 140)
        card_w = (s.im.size[0] - 2 * s.left) / SCALE
        mw = want_m if want_m is not None else card_w - 22
        # Found by colour, so within a pixel: what matters is the 250 dp jump.
        good = m is not None and t is not None and abs(m - mw) < 1.0 and abs(t - want_t) < 1.0
        ok &= good
        print(f"{what:9s} f{n}: marker at {m:.2f} dp (want {mw:.2f}), token at {t:.2f} dp "
              f"(want {want_t}) {'ok' if good else 'WRONG'}")

    a = shots[BEFORE].card()
    b = shots[AFTER].card()
    same = a.size == b.size and a.tobytes() == b.tobytes()
    ok &= same
    print(f"the card before the tap and after the trip: {'identical' if same else 'DIFFERENT'} "
          f"({a.size[0]}x{a.size[1]} px)")

    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
