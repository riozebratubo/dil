#!/usr/bin/env python3
"""v8 stage 2 on the device: tapping Spring flips `springOn`, and the ball's x
moves on its spring -- through positions between the two values, past 250 and
back -- instead of jumping, and comes to rest on 250 dp exactly.

    python tests/runtime-anim-states/device_spring.py

The v8 page must be showing (<serial>: the Spring button at 540,2025, the
physics card from y 1620 to 1950). A phone's screenshots cannot be timed to a
frame, so this takes as many as it can while the spring moves and reports each
x; `measure_spring.py` checks the curve itself frame by frame in the preview.
Shots go to build/v8-shots/dev-spring-*.png.
"""
import io
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402

from PIL import Image

SCALE  = 2.75
BUTTON = (540, 2025)
CARD   = (0, 1620, 1080, 1950)
BALL   = (0xf0, 0x8a, 0x3c)
BG     = (0x1c, 0x1c, 0x24)


def shot():
    return Image.open(io.BytesIO(device.adb("exec-out", "screencap", "-p").stdout)).convert("RGB")


def ball_x(im):
    px = im.load()
    full = sum(abs(a - b) for a, b in zip(BALL, BG))
    sx = sw = 0.0
    for y in range(CARD[1], CARD[3]):
        for x in range(CARD[0], CARD[2]):
            p = px[x, y]
            if sum(abs(a - b) for a, b in zip(p, BALL)) > 60:
                continue
            c = max(0.0, min(1.0, sum(abs(a - b) for a, b in zip(p, BG)) / full))
            sx += (x + 0.5) * c
            sw += c
    # The card's left edge is at 16 dp; the ball is 24 dp wide.
    return (sx / sw) / SCALE - 16.0 - 12.0 if sw else None


def main():
    device.require_front()
    start = ball_x(shot())
    print(f"before: x = {start:.2f} dp")
    target = 250.0 if abs(start - 30.0) < 1.0 else 30.0

    for attempt in range(6):
        device.adb("shell", "input", "swipe", BUTTON[0], BUTTON[1], BUTTON[0], BUTTON[1], 100)
        t0 = time.time()
        xs = []
        for i in range(8):
            im = shot()
            x = ball_x(im)
            xs.append((time.time() - t0, x))
            im.crop(CARD).save(f"build/v8-shots/dev-spring-{i}.png")
        if any(abs(x - start) > 1.0 for _, x in xs):
            break
        print("the press did not take; again")
    else:
        print("the Spring button never took")
        return 1

    for t, x in xs:
        print(f"  {t:5.2f} s after the press: x = {x:7.2f} dp")
    between = [x for _, x in xs if min(start, target) + 1 < x < max(start, target) - 1]
    beyond = [x for _, x in xs if (x > 250.5 if target == 250 else x < 29.5)]
    time.sleep(1.5)
    final = ball_x(shot())
    print(f"at rest: x = {final:.2f} dp")
    print("moved through positions between the two values:", bool(between))
    print("went past the target and came back:", bool(beyond))
    print("rests on the target:", abs(final - target) < 0.1)
    return 0


if __name__ == "__main__":
    sys.exit(main())
