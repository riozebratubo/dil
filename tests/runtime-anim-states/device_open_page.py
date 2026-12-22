#!/usr/bin/env python3
"""Starts the app afresh on the test device and opens one of the DIL screen's
pages, so a device script begins from the page's initial state.

    python tests/runtime-anim-states/device_open_page.py [layout|animation]

<serial>'s pixels: "Open DIL screen" at 504,273 in the gallery; "v8 animation"
at 387,513 and "v8 layout" at 624,512 in the header.
"""
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402

# Each page's button, and a point in its padding, clear of the label, which is
# purple while the page shows.
PAGES = {"animation": ((387, 513), (275, 513)), "layout": ((624, 512), (540, 512))}


PURPLE = (0x7a, 0x5a, 0xf0)


def press(x, y):
    device.adb("shell", "input", "swipe", x, y, x, y, 120)


def purple_at(x, y):
    import io
    from PIL import Image
    im = Image.open(io.BytesIO(device.adb("exec-out", "screencap", "-p").stdout)).convert("RGB")
    return sum(abs(a - b) for a, b in zip(im.getpixel((x, y)), PURPLE)) <= 30


def press_until(x, y, px, py):
    """Presses until the pixel at px, py is a selected button's purple: MIUI
    drops some injected presses."""
    for _ in range(4):
        press(x, y)
        time.sleep(1.5)
        if purple_at(px, py):
            return True
    return False


def main():
    page = sys.argv[1] if len(sys.argv) > 1 else "layout"
    if not device.awake():
        device.adb("shell", "input", "keyevent", "KEYCODE_WAKEUP")
        time.sleep(1.5)
    device.adb("shell", "am", "force-stop", device.APP)
    device.adb("shell", "am", "start", "-n", device.APP + "/android.app.NativeActivity")
    time.sleep(2.5)
    device.require_front()
    # The DIL screen opens on its first page, whose button is selected.
    if not press_until(504, 273, 60, 402):
        print("the DIL screen did not open")
        return 1
    (x, y), (px, py) = PAGES[page]
    if not press_until(x, y, px, py):
        print(f"the {page} page did not open")
        return 1
    print(f"opened the {page} page")
    return 0


if __name__ == "__main__":
    sys.exit(main())
