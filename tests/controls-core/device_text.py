#!/usr/bin/env python3
"""v10 stage 3 on the test device: a combo box opens a list over the screen,
picking a row closes it, and the back key closes it as well.

    python tests/controls-core/device_text.py [--no-start]

The list is drawn by the overlay, so what says it is open is a block of the
popup's own colour below the box -- pixels that belong to no element the page
laid out. Everything is found on the screenshot, so a layout that shifts by a
few pixels does not break the check.
"""
import io
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
sys.path.insert(0, os.path.dirname(__file__))
import device          # noqa: E402
import device_open     # noqa: E402
from PIL import Image  # noqa: E402

SHOTS = os.path.join(os.path.dirname(__file__), "..", "..", "build", "v10-shots")

BOX   = (0x36, 0x34, 0x3b)   # surfaceContainerHighest: a text field's box
POPUP = (0x2b, 0x29, 0x30)   # surfaceContainerHigh: the list that opens over it

failures = 0


def check(ok, what):
    global failures
    print(("PASS  " if ok else "FAIL  ") + what)
    if not ok:
        failures += 1


def shot(name=None):
    im = Image.open(io.BytesIO(device.adb("exec-out", "screencap", "-p").stdout)).convert("RGB")
    if name:
        os.makedirs(SHOTS, exist_ok=True)
        im.save(os.path.join(SHOTS, name))
    return im


def near(a, b, tol=8):
    return max(abs(x - y) for x, y in zip(a, b)) <= tol


def press(x, y, ms=150, settle=1.2):
    device.require_front()
    device.adb("shell", "input", "swipe", x, y, x, y, ms)
    time.sleep(settle)


def count_of(im, colour, y_from, y_to, tol=8):
    n = 0
    for y in range(y_from, min(y_to, im.height), 4):
        for x in range(0, im.width, 4):
            if near(im.getpixel((x, y)), colour, tol):
                n += 1
    return n


# The combo box: the lowest field-coloured box on the page, which is the one
# under the text field and the text area.
def find_combo(im):
    rows = []
    for y in range(700, im.height - 400, 4):
        run = 0
        best = 0
        start = 0
        at = 0
        for x in range(0, im.width, 4):
            if near(im.getpixel((x, y)), BOX):
                if run == 0:
                    start = x
                run += 4
                if run > best:
                    best, at = run, start
            else:
                run = 0
        if best > 200:
            rows.append((y, at, at + best))
    if not rows:
        return None
    # The combo is the last such box before the delegates.
    y, x0, x1 = rows[-1]
    return ((x0 + x1) // 2, y)


def main():
    why = device_open.open_page("--no-start" not in sys.argv)
    if why:
        print(why)
        return 1
    device_open.scroll(3)
    time.sleep(0.8)

    im = shot("dev-s3-before.png")
    spot = find_combo(im)
    check(spot is not None, "a ComboBox is drawn on the page")
    if not spot:
        return 1
    cx, cy = spot
    below_before = count_of(im, POPUP, cy + 40, cy + 500)

    press(cx, cy)
    im = shot("dev-s3-opened.png")
    below_open = count_of(im, POPUP, cy + 40, cy + 500)
    check(below_open > below_before + 200,
          "tapping it opens a list over the screen (%d -> %d)" % (below_before, below_open))

    # A row of it, two rows down: picking closes the list.
    press(cx, cy + 150)
    im = shot("dev-s3-picked.png")
    below_picked = count_of(im, POPUP, cy + 40, cy + 500)
    check(below_picked <= below_before + 200, "picking a row closes it")

    # The back key closes it too, without picking.
    press(cx, cy)
    im = shot()
    check(count_of(im, POPUP, cy + 40, cy + 500) > below_before + 200, "it opens again")
    device.adb("shell", "input", "keyevent", "KEYCODE_BACK")
    time.sleep(1.2)
    im = shot("dev-s3-back.png")
    check(count_of(im, POPUP, cy + 40, cy + 500) <= below_before + 200,
          "the back key closes it")
    ok, what = device.in_front()
    check(ok, "...and the app is still in front (%s)" % what)

    print("%s" % ("all passed" if not failures else "%d failed" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
