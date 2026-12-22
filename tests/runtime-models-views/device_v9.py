#!/usr/bin/env python3
"""The test device, for v9's checks.

    python tests/runtime-models-views/device_v9.py open [page]     start the app afresh and open a page
    python tests/runtime-models-views/device_v9.py shot out.png [x0,y0,x1,y1]

`page` is `models` (default). <serial>'s pixels: "Open DIL screen" at 504,273
in the gallery; each header button's padding turns purple while its page shows.
Imported by the other v9 device scripts for press(), shot() and open_page().
"""
import io
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402

PURPLE = (0x7a, 0x5a, 0xf0)

# Each page's button, and a point in its padding, clear of the label.
PAGES = {
    "animation": ((387, 513), (275, 513)),
    "layout": ((624, 512), (540, 512)),
    "models": ((842, 512), (752, 512)),
}


def shot():
    from PIL import Image
    return Image.open(io.BytesIO(device.adb("exec-out", "screencap", "-p").stdout)).convert("RGB")


def press(x, y, ms=120):
    device.adb("shell", "input", "swipe", x, y, x, y, ms)


def near(a, b, tol=30):
    return sum(abs(p - q) for p, q in zip(a, b)) <= tol


def press_until(x, y, px, py, colour=PURPLE, tries=4):
    """Presses until the pixel at px, py is `colour`: MIUI drops some injected
    presses."""
    for _ in range(tries):
        press(x, y)
        time.sleep(1.5)
        if near(shot().getpixel((px, py)), colour):
            return True
    return False


def open_page(page="models"):
    if not device.awake():
        device.adb("shell", "input", "keyevent", "KEYCODE_WAKEUP")
        time.sleep(1.5)
    device.adb("shell", "am", "force-stop", device.APP)
    device.adb("shell", "am", "start", "-n", device.APP + "/android.app.NativeActivity")
    time.sleep(2.5)
    device.require_front()
    if not press_until(504, 273, 60, 402):
        print("the DIL screen did not open")
        return False
    (x, y), (px, py) = PAGES[page]
    if not press_until(x, y, px, py):
        print(f"the {page} page did not open")
        return False
    return True


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    if argv[0] == "open":
        page = argv[1] if len(argv) > 1 else "models"
        ok = open_page(page)
        print(("opened the %s page" % page) if ok else "failed")
        return 0 if ok else 1
    if argv[0] == "shot":
        im = shot()
        if len(argv) > 2:
            im = im.crop(tuple(int(v) for v in argv[2].split(",")))
        im.save(argv[1])
        print("wrote %s %dx%d" % (argv[1], im.size[0], im.size[1]))
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
