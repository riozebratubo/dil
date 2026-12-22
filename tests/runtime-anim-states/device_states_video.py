#!/usr/bin/env python3
"""v8 stage 3 on the device: records the shelf's round trip -- a reversible
transition run forwards, and 2 s later backwards -- and measures the slab in
every recorded frame against the transition's model.

    python tests/runtime-anim-states/device_states_video.py

The v8 page must be showing, scrolled to the bottom (<serial>: Round trip at
429,2112, the shelf card from y 1629 to 2040). Before the press and after the
trip a lossless screenshot of the card is taken; the two must be identical.

The model is measure_states.py's: forwards, width 60 -> 290 dp along InCubic in
600 ms, then colour blue -> red in 400, then opacity 0.5 -> 1 in 400; backwards,
opacity, colour, then width along 1 - InCubic(1 - p). The start of each run is
fitted to the recording. A recorded frame's timestamp says when it was shown,
which is within a frame of when the app sampled its clock, so each frame is
compared with the model anywhere within one frame period of its timestamp; how
far each needed to move is reported.

The video, the two card shots and the measurements go to build/v8-shots/.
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
BUTTON = (429, 2112)
CARD = (30, 1600, 1050, 2060)          # a box the shelf card is inside
OUT = "build/v8-shots/dev-states.mp4"

BG = (0x1c, 0x1c, 0x24)
BLUE = (0x5a, 0x9a, 0xe0)
RED = (0xe0, 0x5a, 0x5a)
MARKER = (0xe0, 0xc0, 0x5a)
TOKEN = (0x5a, 0xe0, 0xa0)


def dist(a, b):
    return sum(abs(int(x) - int(y)) for x, y in zip(a, b))


def screenshot():
    return Image.open(io.BytesIO(device.adb("exec-out", "screencap", "-p").stdout)).convert("RGB")


def card_edges(get, w, h, tol):
    """(left, top) of the shelf card in a picture read through get(x, y) -> RGB."""
    x = int(60 * w / 1080)          # inside the card, left of everything on it
    y = int(CARD[3] * h / 2400)
    while y > 0 and dist(get(x, y), BG) > tol:
        y -= 1
    while y > 0 and dist(get(x, y), BG) <= tol:
        y -= 1
    top = y + 1
    mid = top + int(40 * h / 2400)
    left = x
    while dist(get(left - 1, mid), BG) <= tol:
        left -= 1
    return left, top


def slab(get, left, top, k, tol):
    """(width in dp, inner colour) along the slab's middle row; k is px per dp."""
    y = int(top + 22 * k)
    x0 = int(left + 30 * k)
    inner = get(x0, y)
    span = max(dist(inner, BG), 1)
    x = x0
    while dist(get(x + 1, y), inner) <= tol:
        x += 1
    right = x + 1 + min(dist(get(x + 1, y), BG) / span, 1.0)
    x = x0
    while dist(get(x - 1, y), inner) <= tol:
        x -= 1
    lft = x - min(dist(get(x - 1, y), BG) / span, 1.0)
    return (right - lft) / k, inner


def centre(get, left, top, k, w, colour, y0, y1, tol):
    sx = n = 0
    for y in range(int(top + y0 * k), int(top + y1 * k), 2):
        for x in range(left, w - 20, 2):
            if dist(get(x, y), colour) <= tol:
                sx += x
                n += 1
    return (sx / n - left) / k if n else None


def in_cubic(t):
    return t * t * t


def clamp(v):
    return min(max(v, 0.0), 1.0)


def blend(c, a):
    return tuple(b * (1 - a) + v * a for b, v in zip(BG, c))


def mix(a, b, k):
    return tuple(x + (y - x) * k for x, y in zip(a, b))


def forward(ms):
    w = 60 + 230 * in_cubic(clamp(ms / 600))
    return w, blend(mix(BLUE, RED, clamp((ms - 600) / 400)), 0.5 + 0.5 * clamp((ms - 1000) / 400))


def backward(ms):
    w = 290 + (60 - 290) * (1 - in_cubic(1 - clamp((ms - 800) / 600)))
    return w, blend(mix(RED, BLUE, clamp((ms - 400) / 400)), 1 - 0.5 * clamp(ms / 400))


def error(model, w, rgb, ms):
    mw, mc = model(ms)
    return max(abs(w - mw) / 1.0, max(abs(a - b) for a, b in zip(rgb, mc)) / 4.0)


def best_within(model, w, rgb, ms, period):
    """The smallest error, and the shift that gives it, within a period of ms."""
    best = (error(model, w, rgb, ms), 0.0)
    s = -period
    while s <= period:
        e = error(model, w, rgb, ms + s)
        if e < best[0] - 1e-9:
            best = (e, s)
        s += 1.0
    return best


def fit(model, samples, lo, hi, period):
    best = None
    t0 = lo
    while t0 <= hi:
        worst = max(best_within(model, w, rgb, t - t0, period)[0] for t, w, rgb in samples)
        if best is None or worst < best[1]:
            best = (t0, worst)
        t0 += 2.0
    return best


def main():
    device.require_front()
    before = screenshot()
    left, top = card_edges(lambda x, y: before.getpixel((x, y)), 1080, 2400, 2)
    box = (left, top, 1080 - left, int(top + 150 * SCALE))
    before.crop(box).save("build/v8-shots/dev-states-before.png")
    w0, inner0 = slab(lambda x, y: before.getpixel((x, y)), left, top, SCALE, 6)
    print(f"card at {left},{top} px; slab {w0:.2f} dp wide, {inner0}")
    if abs(w0 - 60) > 0.5:
        print("the shelf is not at rest in its base state")
        return 1

    device.adb("shell", "rm", "-f", "/sdcard/dil-states.mp4")
    rec = subprocess.Popen([device.ADB, "-s", device.SERIAL, "shell", "screenrecord",
                            "--time-limit", "10", "--bit-rate", "20000000", "/sdcard/dil-states.mp4"])
    time.sleep(1.2)
    # MIUI drops some injected presses: press until the card changes (the
    # marker jumps at once), at most three times.
    for attempt in range(3):
        device.adb("shell", "input", "swipe", BUTTON[0], BUTTON[1], BUTTON[0], BUTTON[1], 100)
        time.sleep(0.2)
        if screenshot().crop(box).tobytes() != before.crop(box).tobytes():
            print(f"the press took on attempt {attempt + 1}")
            break
    rec.wait()
    time.sleep(0.5)
    device.adb("pull", "/sdcard/dil-states.mp4", OUT)

    after = screenshot()
    after.crop(box).save("build/v8-shots/dev-states-after.png")

    cap = cv2.VideoCapture(OUT)
    rows = []
    vw = vh = 0
    vleft = vtop = None
    while True:
        ok, frame = cap.read()
        if not ok:
            break
        t = cap.get(cv2.CAP_PROP_POS_MSEC)
        vh, vw = frame.shape[:2]
        get = lambda x, y, f=frame: (int(f[y][x][2]), int(f[y][x][1]), int(f[y][x][0]))
        if vleft is None:
            vleft, vtop = card_edges(get, vw, vh, 10)
        k = SCALE * vw / 1080
        w, rgb = slab(get, vleft, vtop, k, 12)
        m = centre(get, vleft, vtop, k, vw, MARKER, 44, 68, 30)
        tk = centre(get, vleft, vtop, k, vw, TOKEN, 76, 140, 30)
        rows.append((t, w, rgb, m, tk))
    print(f"{len(rows)} frames, {vw}x{vh}, card at {vleft},{vtop}")

    gaps = sorted(b[0] - a[0] for a, b in zip(rows, rows[1:]))
    period = gaps[len(gaps) // 2]
    print(f"median frame gap {period:.1f} ms")

    # Where each run begins: the marker jumps right, then back left.
    right = [i for i, r in enumerate(rows) if r[3] is not None and r[3] > 200]
    if not right:
        print("the press did not take")
        return 1
    i0, i1 = right[0], right[-1] + 1
    fwd = [(t, w, rgb) for t, w, rgb, _, _ in rows[i0 - 3:i1]]
    back = [(t, w, rgb) for t, w, rgb, _, _ in rows[i1 - 1:]]
    t_f, e_f = fit(forward, fwd, rows[i0 - 1][0] - 40, rows[i0][0] + 5, period)
    t_b, e_b = fit(backward, back, rows[i1 - 1][0] - 40, rows[i1][0] + 5, period)

    lines = []
    worst_w = worst_c = 0.0
    shifted = 0
    for label, model, t0, part in (("forwards", forward, t_f, fwd), ("backwards", backward, t_b, back)):
        lines.append(f"{label}: begins {t0:.0f} ms into the recording; worst score {e_f if model is forward else e_b:.2f}")
        for t, w, rgb in part:
            e, s = best_within(model, w, rgb, t - t0, period)
            mw, mc = model(t - t0 + s)
            worst_w = max(worst_w, abs(w - mw))
            worst_c = max(worst_c, max(abs(a - b) for a, b in zip(rgb, mc)))
            shifted += abs(s) > period / 2
            lines.append(f"  {t:7.1f} {t - t0:7.1f} ms  shift {s:+5.0f}  width {w:7.2f} (model {mw:7.2f})  "
                         f"pixel {rgb} (model {tuple(round(v) for v in mc)})")
    total = len(fwd) + len(back)
    lines.append(f"backwards begins {t_b - t_f:.0f} ms after forwards (the pause ends on the first "
                 f"frame 2000 ms or more after the one Round trip started in, and its first action "
                 f"waited a frame: between {2000 - period:.0f} and 2000 ms)")
    lines.append(f"{total} frames: width within {worst_w:.2f} dp, colour within {worst_c:.0f} of 255 "
                 f"(video); {shifted} needed more than half a frame of shift")

    # The marker and the token jump: right and to the far box while wide.
    jumps_ok = all(r[3] is not None and r[4] is not None and r[3] > 300 and abs(r[4] - 268) < 2
                   for r in rows[i0 + 1:i1 - 1])
    home_ok = all(r[3] is not None and r[4] is not None and abs(r[3] - 22) < 2 and abs(r[4] - 42) < 2
                  for r in rows[i1 + 1:])
    lines.append(f"marker and token away while wide: {jumps_ok}; home once back: {home_ok}")

    same = before.crop(box).tobytes() == after.crop(box).tobytes()
    lines.append(f"card before and after the trip (lossless screenshots): "
                 f"{'identical' if same else 'DIFFERENT'}")

    text = "\n".join(lines)
    print(text)
    with open("build/v8-shots/dev-states.txt", "w") as f:
        f.write(text + "\n")
    return 0 if same and jumps_ok and home_ok else 1


if __name__ == "__main__":
    sys.exit(main())
