#!/usr/bin/env python3
"""v10 stage 2 on the test device: the basic controls answer a finger, and a
button grows to the label a screen puts in it.

    python tests/controls-core/device_controls.py [--no-start]

What it does, on <serial> (1080 x 2400, scale 2.75), with the "v10 controls"
page opened by device_open.py:

  * taps the checked CheckBox and reads the box back: filled in the accent,
    empty after a tap, filled again after another;
  * taps the Switch and checks its thumb moved along the track;
  * drags a Slider and checks more of its groove is filled;

A button whose label the screen replaced is checked in the windowless
controls-test instead: on the phone it sits at the very bottom of the page,
where a tap lands on the navigation bar as often as on it.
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

PRIMARY    = (0xd0, 0xbc, 0xff)   # Material dark: the accent
ON_PRIMARY = (0x38, 0x1e, 0x72)   # ...what is drawn on it: a Switch's thumb
TERTIARY   = (0xef, 0xb8, 0xc8)   # the replaced label's colour
BUTTON     = (0x1d, 0x1b, 0x20)   # surfaceContainerLow: a Button's own colour

# The checkable row is found on the screenshot rather than fixed: the box is a
# small square of the accent, and the Switch's thumb the onPrimary blob on the
# same row.
CHECK_ROWS = (2000, 2250)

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


def near(a, b, tol=14):
    return max(abs(x - y) for x, y in zip(a, b)) <= tol


def press(x, y, ms=150, settle=0.9):
    device.require_front()
    device.adb("shell", "input", "swipe", x, y, x, y, ms)
    time.sleep(settle)


def swipe(x0, y0, x1, y1, ms=300):
    device.require_front()
    device.adb("shell", "input", "swipe", x0, y0, x1, y1, ms)
    time.sleep(1.0)


def runs(im, y, colour, least=10, tol=14):
    out, start = [], None
    for x in range(im.width):
        hit = near(im.getpixel((x, y)), colour, tol)
        if hit and start is None:
            start = x
        elif not hit and start is not None:
            if x - start >= least:
                out.append((start, x))
            start = None
    if start is not None and im.width - start >= least:
        out.append((start, im.width))
    return out


# The row holding the checked CheckBox: its box is 18 dp -- about 50 px -- of
# the accent, with the Switch's track further along it.
def find_checkables(im):
    for y in range(CHECK_ROWS[0], CHECK_ROWS[1], 2):
        boxes = [r for r in runs(im, y, PRIMARY, least=30, tol=10) if 30 <= r[1] - r[0] <= 70]
        thumbs = [r for r in runs(im, y, ON_PRIMARY, least=30, tol=10) if 40 <= r[1] - r[0] <= 90]
        if boxes and thumbs:
            return y, (boxes[0][0] + boxes[0][1]) // 2, (thumbs[0][0] + thumbs[0][1]) // 2
    return None, 0, 0


def checkables():
    im = shot("dev-s2-checkables.png")
    y, bx, tx = find_checkables(im)
    check(y is not None, "a checked CheckBox and a Switch are drawn on one row")
    if y is None:
        return

    press(bx, y)
    check(not near(shot().getpixel((bx, y)), PRIMARY, 10), "tapping the box empties it")
    press(bx, y)
    check(near(shot().getpixel((bx, y)), PRIMARY, 10), "and tapping it again fills it")

    press(tx, y)
    after = runs(shot("dev-s2-switch.png"), y, ON_PRIMARY, least=20, tol=10)
    moved = (not after) or abs(((after[0][0] + after[0][1]) // 2) - tx) > 30
    check(moved, "tapping the Switch moves its thumb")
    press(tx, y)


# The first Slider one scroll down: its groove is a straight bar, so the run of
# accent on one row is the same a few rows below -- which a ring or a round
# button is not -- and the handle is the accent well above the groove.
def find_slider(im):
    for y in range(900, 2250, 2):
        r = runs(im, y, PRIMARY, least=120, tol=10)
        if not r:
            continue
        x0, x1 = r[0]
        below = runs(im, y + 4, PRIMARY, least=120, tol=10)
        if not below or abs(below[0][0] - x0) > 2 or abs(below[0][1] - x1) > 2:
            continue
        if near(im.getpixel((min(x1 - 8, im.width - 1), y - 16)), PRIMARY, 12):
            return y, x1
    return None, 0


def slider():
    device_open.scroll(1)
    im = shot("dev-s2-values.png")
    SLIDER_ROW, x1 = find_slider(im)
    check(SLIDER_ROW is not None, "a Slider's groove and handle are drawn")
    if SLIDER_ROW is None:
        return
    swipe(x1 - 6, SLIDER_ROW, x1 + 240, SLIDER_ROW, 320)
    after = runs(shot("dev-s2-slider.png"), SLIDER_ROW, PRIMARY, least=100, tol=10)
    check(bool(after) and after[0][1] > x1 + 80,
          "dragging it right fills more of it (%d -> %s)" % (x1, after[0][1] if after else "-"))
    if not after:
        return
    swipe(after[0][1] - 6, SLIDER_ROW, 140, SLIDER_ROW, 320)
    back = runs(shot(), SLIDER_ROW, PRIMARY, least=40, tol=10)
    check(bool(back) and back[0][1] < x1, "and dragging it left empties it again")


def main():
    why = device_open.open_page("--no-start" not in sys.argv)
    if why:
        print(why)
        return 1
    checkables()
    slider()
    print("%s" % ("all passed" if not failures else "%d failed" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
