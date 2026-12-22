#!/usr/bin/env python3
"""v8 stage 4 on the device: records the layout page while its buttons are
pressed and measures every recorded frame against the transitions' models --
the ones measure_layout_anim.py checks in the preview.

    python tests/runtime-anim-states/device_layout_video.py

The layout page must be showing (<serial>), freshly started: three copies in
the row, the lead shown, the board at rest on the left. Three recordings:
    add      the fourth copy drops in: y from -30 dp along OutBack, opacity from 0
    lead     the lead square goes: the copies slide 44 dp left along OutCubic
    across   the puck swaps anchors along OutCubic and the coin crosses along
             InOutQuad, 600 ms; then back, forwards again, and the board is
             compared, lossless, with how it started
A frame's timestamp says when it was shown, which is within a frame of when the
app sampled its clock, so each frame is compared with the model anywhere within
one frame period; how many needed more than half a period is reported.
"""
import io
import os
import subprocess
import sys
import time

import cv2
from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402

SCALE = 2.75
OUT = "build/v8-shots"

BG = (0x1c, 0x1c, 0x24)
BLUE = (0x5a, 0x9a, 0xe0)
GREEN = (0x5a, 0xe0, 0xa0)
PUCK = (0xf0, 0x8a, 0x3c)
COIN = (0xc0, 0x5a, 0xe0)


def dist(a, b):
    return sum(abs(int(x) - int(y)) for x, y in zip(a, b))


def screenshot():
    return Image.open(io.BytesIO(device.adb("exec-out", "screencap", "-p").stdout)).convert("RGB")


def cards(get, w, h, tol):
    """(left, top) of the page's two cards, down the column x = 60 from y 600."""
    out = []
    x, y = int(60 * w / 1080), int(600 * h / 2400)
    while y < h - 1 and len(out) < 2:
        if dist(get(x, y), BG) <= tol and dist(get(x, y - 1), BG) > tol:
            mid = int(y + 30 * w / 1080)
            left = x
            while dist(get(left - 1, mid), BG) <= tol:
                left -= 1
            out.append((left, y))
            while y < h - 1 and dist(get(x, y), BG) <= tol:
                y += 1
        y += 1
    return out


def buttons(im):
    """Centres of the three purple buttons under the board, px."""
    px = im.load()
    (_, _), (_, bt) = cards(lambda x, y: px[x, y], im.size[0], im.size[1], 2)
    y = int(bt + 132 * SCALE + 10 * SCALE + 5 * SCALE)   # above the labels
    runs, start = [], None
    for x in range(im.size[0]):
        on = dist(px[x, y], (0x7a, 0x5a, 0xf0)) <= 30
        if on and start is None:
            start = x
        if not on and start is not None:
            runs.append(((start + x) // 2, y))
            start = None
    return runs


def blob(get, x0, y0, x1, y1, colour, tol=60, step=2):
    sx = sy = n = 0
    for y in range(int(y0), int(y1), step):
        for x in range(int(x0), int(x1), step):
            if dist(get(x, y), colour) <= tol:
                sx += x
                sy += y
                n += 1
    return (sx / n, sy / n) if n else None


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


def record(name, press, changed, seconds=4):
    """Records while pressing `press` until `changed()`; returns the video's frames."""
    path = f"/sdcard/dil-{name}.mp4"
    device.adb("shell", "rm", "-f", path)
    rec = subprocess.Popen([device.ADB, "-s", device.SERIAL, "shell", "screenrecord",
                            "--time-limit", str(seconds), "--bit-rate", "20000000", path])
    time.sleep(1.2)
    for attempt in range(3):
        for p in press:
            device.adb("shell", "input", "swipe", p[0], p[1], p[0], p[1], 100)
            time.sleep(0.15)
        if changed():
            print(f"{name}: the press took on attempt {attempt + 1}")
            break
    rec.wait()
    time.sleep(0.5)
    local = os.path.join(OUT, f"dev-{name}.mp4")
    device.adb("pull", path, local)
    cap = cv2.VideoCapture(local)
    frames = []
    while True:
        ok, f = cap.read()
        if not ok:
            break
        frames.append((cap.get(cv2.CAP_PROP_POS_MSEC), f))
    return frames


def getter(f):
    return lambda x, y: (int(f[y][x][2]), int(f[y][x][1]), int(f[y][x][0]))


def check(name, samples, model, period, tol, move_tol=1.0):
    """Fits the start, compares within a period of slack; returns (ok, text)."""
    rest = model(-1.0e6)
    moving = [t for t, v in samples if abs(v - rest) > move_tol]
    if not moving:
        return False, f"{name}: nothing moved"
    first = moving[0]
    best = None
    # Any shift within a frame period, a millisecond at a time: at the fastest
    # point of a curve a few ms is a few dp.
    shifts = [float(s) for s in range(-int(period), int(period) + 1)]
    t0 = first - 300.0
    while t0 <= first + 5.0:
        worst = 0.0
        for t, v in samples:
            e = min(abs(v - model(t - t0 + s)) for s in shifts)
            worst = max(worst, e)
        if best is None or worst < best[1]:
            best = (t0, worst)
        t0 += 1.0
    t0, worst = best
    shifted = 0
    for t, v in samples:
        if abs(v - model(t - t0)) > min(abs(v - model(t - t0 + s)) for s in (-period / 2, period / 2)) + 0.05:
            shifted += 1
    ok = worst < tol
    return ok, (f"{name}: begins {t0:.0f} ms in; {len(samples)} frames within {worst:.2f} of the model; "
                f"{shifted} nearer half a frame off")


def main():
    device.require_front()
    start = screenshot()
    start.save(os.path.join(OUT, "dev-layout-start.png"))
    px = start.load()
    (rl, rt), (bl, bt) = cards(lambda x, y: px[x, y], 1080, 2400, 2)
    btns = buttons(start)
    print(f"row card at {rl},{rt}; board at {bl},{bt}; buttons {btns}")
    if len(btns) != 3:
        print("the layout page is not showing")
        return 1
    board_box = (bl, bt, 1080 - bl, int(bt + 132 * SCALE))
    row_box = (rl, rt, 1080 - rl, int(rt + 110 * SCALE))
    lines = []
    ok = True

    def differs(box, before):
        return lambda: screenshot().crop(box).tobytes() != before.crop(box).tobytes()

    # ---- add ------------------------------------------------------------------------
    frames = record("add", [btns[0]], differs(row_box, start))
    ys, alphas = [], []
    period = 16.6
    for t, f in frames:
        get = getter(f)
        h, w = f.shape[:2]
        k = SCALE * w / 1080
        col = int(rl * w / 1080 + (12 + 4 * 44 + 18) * k)
        ct = rt * h / 2400
        top = None
        for y in range(int(ct), int(ct + 90 * k)):
            p = get(col, y)
            if dist(p, BG) > 16 and p[1] > p[0] + 20:
                top = y
                break
        if top is None:
            continue
        mid = get(col, int(top + 18 * k))
        alpha = (mid[1] - BG[1]) / (GREEN[1] - BG[1])
        if alpha < 0.15:
            continue   # too faint to find its edge in a compressed frame
        cov = min(dist(get(col, top), BG) / max(dist(mid, BG), 1), 1.0)
        ys.append((t, (top + 1 - cov - ct) / k - 40))
        alphas.append((t, alpha))
    if len(frames) > 2:
        period = sorted(b[0] - a[0] for a, b in zip(frames, frames[1:]))[len(frames) // 2]
    good, text = check("add y", ys, lambda ms: -30 + 30 * out_back(clamp(ms / 450)), period, 1.5)
    ok &= good
    lines.append(text)
    good, text = check("add opacity", alphas, lambda ms: clamp(ms / 450), period, 0.06, 0.02)
    ok &= good
    lines.append(text)

    # ---- lead -----------------------------------------------------------------------
    now = screenshot()
    frames = record("lead", [btns[1]], differs(row_box, now))
    xs = []
    for t, f in frames:
        get = getter(f)
        h, w = f.shape[:2]
        k = SCALE * w / 1080
        cl = rl * w / 1080
        row = int(rt * h / 2400 + (40 + 18) * k)
        full = dist(BLUE, BG)
        for x in range(int(cl + 2), int(cl + 150 * k)):
            if dist(get(x, row), BLUE) <= 24:
                cov = min(dist(get(x - 1, row), BG) / full, 1.0)
                xs.append((t, (x - cov - cl) / k - 12))
                break
    good, text = check("lead x", xs, lambda ms: 44 - 44 * out_cubic(clamp(ms / 450)), period, 1.2)
    ok &= good
    lines.append(text)

    # ---- across, and back ---------------------------------------------------------------
    now = screenshot()
    frames = record("across", [btns[2]], differs(board_box, now))
    pucks, coins, ys_c = [], [], []
    right = 0.0
    for t, f in frames:
        get = getter(f)
        h, w = f.shape[:2]
        k = SCALE * w / 1080
        cl, ct = bl * w / 1080, bt * h / 2400
        width = (w - 2 * cl) / k
        right = width - 12 - 28
        p = blob(get, cl, ct, w - cl, ct + 45 * k, PUCK)
        c = blob(get, cl, ct + 50 * k, w - cl, ct + 130 * k, COIN)
        if p:
            pucks.append((t, (p[0] - cl) / k - 14))
        if c:
            coins.append((t, (c[0] - cl) / k - 16))
            ys_c.append((c[1] - ct) / k)
    good, text = check("puck x", pucks, lambda ms: 12 + (right - 12) * out_cubic(clamp(ms / 600)), period, 1.5)
    ok &= good
    lines.append(text)
    good, text = check("coin x", coins, lambda ms: 28 + 228 * in_out_quad(clamp(ms / 600)), period, 1.5)
    ok &= good
    lines.append(text)
    spread = max(ys_c) - min(ys_c) if ys_c else 99
    lines.append(f"coin y spreads {spread:.2f} dp while it crosses")
    ok &= spread < 1.0

    across = screenshot()
    frames = record("back", [btns[2]], differs(board_box, across))
    back = screenshot()
    same = back.crop(board_box).tobytes() == start.crop(board_box).tobytes()
    lines.append(f"the board after going across and back (lossless): {'identical' if same else 'DIFFERENT'}")
    ok &= same

    text = "\n".join(lines)
    print(text)
    with open(os.path.join(OUT, "dev-layout.txt"), "w") as fh:
        fh.write(text + "\n")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
