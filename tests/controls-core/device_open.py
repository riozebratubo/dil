#!/usr/bin/env python3
"""Opens the app's "v10 controls" page on the test device and leaves it there,
optionally scrolled down and screenshotted.

    python tests/controls-core/device_open.py [--scroll <n>] [--shot <file.png>]

MIUI drops injected presses now and then, so each press is repeated until the
page's header button is the accent colour, which is what says it is open.
"""
import io
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402
from PIL import Image  # noqa: E402

SHOTS = os.path.join(os.path.dirname(__file__), "..", "..", "build", "v10-shots")

GALLERY_BUTTON = (504, 273)     # "Open DIL screen", in the ImGui gallery
PAGE0_PAD      = (60, 402)      # the first page's button padding, once DIL is up
PAGE_BUTTON    = (165, 797)     # "v10 controls"
PAGE_PAD       = (60, 797)
ACCENT         = (0xd0, 0xbc, 0xff)   # Material dark primary, what a highlighted button is


def shot(name=None):
    im = Image.open(io.BytesIO(device.adb("exec-out", "screencap", "-p").stdout)).convert("RGB")
    if name:
        os.makedirs(SHOTS, exist_ok=True)
        im.save(os.path.join(SHOTS, name))
    return im


def near(a, b, tol=10):
    return max(abs(x - y) for x, y in zip(a, b)) <= tol


def press_until(x, y, spot, tries=5):
    for _ in range(tries):
        device.require_front()
        device.adb("shell", "input", "swipe", x, y, x, y, 150)
        time.sleep(1.5)
        if near(shot().getpixel(spot), ACCENT):
            return True
    return False


def open_page(restart=True):
    if not device.awake():
        device.adb("shell", "input", "keyevent", "KEYCODE_WAKEUP")
        time.sleep(1.5)
    if restart:
        device.adb("shell", "am", "force-stop", device.APP)
        device.adb("shell", "am", "start", "-n", device.APP + "/android.app.NativeActivity")
        time.sleep(3.0)
    device.require_front()
    im = shot()
    if near(im.getpixel(PAGE_PAD), ACCENT):
        return ""          # already there, whatever it was showing before
    if not near(im.getpixel(PAGE0_PAD), ACCENT) and not press_until(*GALLERY_BUTTON, spot=PAGE0_PAD):
        return "the DIL screen did not open"
    if not press_until(*PAGE_BUTTON, spot=PAGE_PAD):
        return "the v10 controls page did not open"
    return ""


def scroll(times):
    for _ in range(times):
        device.adb("shell", "input", "swipe", 540, 1900, 540, 900, 400)
        time.sleep(1.2)


def main():
    args = sys.argv[1:]
    n = int(args[args.index("--scroll") + 1]) if "--scroll" in args else 0
    name = args[args.index("--shot") + 1] if "--shot" in args else None
    why = open_page("--no-start" not in args)
    if why:
        print(why)
        return 1
    scroll(n)
    if name:
        shot(name)
        print("wrote " + name)
    else:
        print("opened")
    return 0


if __name__ == "__main__":
    sys.exit(main())
