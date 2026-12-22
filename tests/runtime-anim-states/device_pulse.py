#!/usr/bin/env python3
"""v8 stage 1 on the device: tapping the stage starts the pulse, tapping again
stops it, and a stopped pulse stays where it stopped.

    python tests/runtime-anim-states/device_pulse.py

The v8 page must be showing (<serial>'s pixels: stage at 540,1305). MIUI drops
some injected presses, so each press is repeated until the status line changes.
Shots go to build/v8-shots/dev-pulse-*.png.
"""
import io
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402

from PIL import Image

STAGE = (540, 1305)
LINE  = (0, 590, 1080, 625)       # the status line
BOX   = (40, 1140, 1040, 1470)    # the stage


def shot():
    return Image.open(io.BytesIO(device.adb("exec-out", "screencap", "-p").stdout)).convert("RGB")


def same(a, b, box):
    return list(a.crop(box).getdata()) == list(b.crop(box).getdata())


def press_until_changed(name):
    before = shot()
    for attempt in range(6):
        device.adb("shell", "input", "swipe", STAGE[0], STAGE[1], STAGE[0], STAGE[1], 120)
        time.sleep(0.8)
        after = shot()
        if not same(before, after, LINE):
            after.save(f"build/v8-shots/dev-pulse-{name}.png")
            print(f"{name}: took on press {attempt + 1}")
            return after
    print(f"{name}: the status line never changed")
    sys.exit(1)


def main():
    device.require_front()
    started = press_until_changed("started")
    time.sleep(0.3)
    moving = shot()
    moving.save("build/v8-shots/dev-pulse-moving.png")
    print("stage moves while running:", not same(started, moving, BOX))

    stopped = press_until_changed("stopped")
    time.sleep(0.7)
    later = shot()
    later.save("build/v8-shots/dev-pulse-stopped-later.png")
    print("stage still once stopped:", same(stopped, later, BOX))

    sheet = Image.new("RGB", (3 * 540 + 20, 520), (60, 60, 60))
    for i, im in enumerate([started, moving, later]):
        sheet.paste(im.crop((0, 560, 1080, 1600)).resize((540, 520)), (i * 550, 0))
    sheet.save("build/v8-shots/dev-pulse-sheet.png")


if __name__ == "__main__":
    main()
