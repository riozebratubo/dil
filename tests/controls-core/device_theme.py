#!/usr/bin/env python3
"""v10 stage 1 on the test device: the controls gallery recolours when light
and dark are switched from C++ (`setprop debug.dil.theme`, which src/main.cpp
reads) and from the page's own button, and the colours probed on the screen
are the Material Theme's.

    python tests/controls-core/device_theme.py [--no-start]

<serial>'s pixels (1080 x 2400, scale 2.75): "Open DIL screen" 504,273 in the
ImGui gallery, and the "v10 controls" header button 165,797. Everything on the
page itself is found rather than written down: the palette is three rows of
four swatches, each 172 px wide, and the Light button, the panel and the
Checkable button are placed against that grid. A control that grows by a few
pixels moves the page under it, which is what the fixed numbers used to break
on.
"""
import io
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402
from PIL import Image  # noqa: E402

HERE = os.path.dirname(__file__)
SHOTS = os.path.join(HERE, "..", "..", "build", "v10-shots")

# dil/controls/material/theme.dil, both modes.
ROLES = ["primary", "onPrimary", "primaryContainer", "secondaryContainer", "surface",
         "surfaceContainer", "onSurface", "outline", "error", "tertiary"]
DARK = {"primary": "d0bcff", "onPrimary": "381e72", "primaryContainer": "4f378b",
        "secondaryContainer": "4a4458", "surface": "141218", "surfaceContainer": "211f26",
        "onSurface": "e6e0e9", "outline": "938f99", "error": "f2b8b5", "tertiary": "efb8c8"}
LIGHT = {"primary": "6750a4", "onPrimary": "ffffff", "primaryContainer": "eaddff",
         "secondaryContainer": "e8def8", "surface": "fef7ff", "surfaceContainer": "f3edf7",
         "onSurface": "1d1b20", "outline": "79747e", "error": "b3261e", "tertiary": "7d5260"}
# Filled in by find_grid() from the first screenshot of the page.
SPOTS     = []
PANEL     = (0, 0)
CHECKABLE = (0, 0)
LIGHT_BUTTON = (0, 0)

failures = 0


def shot(name=None):
    raw = device.adb("exec-out", "screencap", "-p").stdout
    im = Image.open(io.BytesIO(raw)).convert("RGB")
    if name:
        os.makedirs(SHOTS, exist_ok=True)
        im.save(os.path.join(SHOTS, name))
    return im


def rgb(h):
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))


def near(a, b, tol=6):
    return max(abs(x - y) for x, y in zip(a, b)) <= tol


def press(x, y):
    device.require_front()
    device.adb("shell", "input", "swipe", x, y, x, y, 120)


def press_until(x, y, test, tries=4):
    for _ in range(tries):
        press(x, y)
        time.sleep(1.5)
        if test(shot()):
            return True
    return False


def check(ok, what):
    global failures
    print(("PASS  " if ok else "FAIL  ") + what)
    if not ok:
        failures += 1


# The palette: the widest band of the page where a row of four blocks of equal
# width sits, which is what the swatches are. Everything else is placed against
# it, so the page can grow above without a number here having to change.
def find_grid(im):
    def runs(y):
        out = []
        start = 0
        cur = im.getpixel((0, y))
        for x in range(1, im.width):
            p = im.getpixel((x, y))
            if max(abs(a - b) for a, b in zip(p, cur)) > 6:
                if x - start >= 140:
                    out.append((start, x))
                start, cur = x, p
        return out

    bands = []      # (y, [x centres]) for every line that looks like a row
    for y in range(600, im.height - 200, 4):
        r = [(a, b) for a, b in runs(y) if 150 <= b - a <= 210]
        if len(r) >= 2 and r[0][0] < im.width // 3:
            bands.append((y, [(a + b) // 2 for a, b in r]))
    if not bands:
        return None

    rows = []       # each run of consecutive lines is one row of swatches
    at = 0
    while at < len(bands):
        to = at
        while to + 1 < len(bands) and bands[to + 1][0] - bands[to][0] <= 8:
            to += 1
        if bands[to][0] - bands[at][0] >= 40:
            rows.append((( bands[at][0] + bands[to][0]) // 2, bands[(at + to) // 2][1]))
        at = to + 1
    if len(rows) < 3 or len(rows[0][1]) < 4:
        return None
    return rows[:3]


def place(im):
    global SPOTS, PANEL, CHECKABLE, LIGHT_BUTTON
    rows = find_grid(im)
    if not rows:
        return False
    cols = rows[0][1][:4]   # the four swatches; what is past them is the panel
    SPOTS = [(x, rows[0][0]) for x in cols] + [(x, rows[1][0]) for x in cols] +             [(x, rows[2][0]) for x in cols[:2]]
    # The panel's own colour, to the right of the swatches; the Light button
    # above them; the Checkable button below.
    PANEL        = (cols[3] + 180, rows[1][0])
    LIGHT_BUTTON = (cols[3] + 118, rows[0][0] - 211)
    CHECKABLE    = (cols[0] - 76, rows[2][0] + 372)
    return True


def probe(im, mode, table, label):
    panel = im.getpixel(PANEL)
    check(near(panel, rgb(table["surface"])),
          "%s: panel is %s's surface #%s (got #%02x%02x%02x)" % (label, mode, table["surface"], *panel))
    for role, (x, y) in zip(ROLES, SPOTS):
        got = im.getpixel((x, y))
        check(near(got, rgb(table[role])),
              "%s: %s swatch #%s (got #%02x%02x%02x)" % (label, role, table[role], *got))


def wait_for(test, seconds=4.0):
    end = time.time() + seconds
    while time.time() < end:
        im = shot()
        if test(im):
            return im
        time.sleep(0.4)
    return shot()


def main():
    start = "--no-start" not in sys.argv
    if not device.awake():
        device.adb("shell", "input", "keyevent", "KEYCODE_WAKEUP")
        time.sleep(1.5)
    device.adb("shell", "setprop", "debug.dil.theme", "none")
    if start:
        device.adb("shell", "am", "force-stop", device.APP)
        device.adb("shell", "am", "start", "-n", device.APP + "/android.app.NativeActivity")
        time.sleep(3.0)
        device.require_front()
        header = rgb(DARK["primary"])
        if not press_until(504, 273, lambda im: near(im.getpixel((60, 402)), header, 10)):
            print("the DIL screen did not open")
            return 1
        if not press_until(165, 797, lambda im: near(im.getpixel((60, 797)), header, 10)):
            print("the v10 controls page did not open")
            return 1

    time.sleep(1.2)   # the property is read once a second
    im = shot("dev-s1-dark.png")
    if not place(im):
        print("the palette is not on the screen; is the v10 controls page open?")
        return 1
    probe(im, "dark", DARK, "at start")

    # From C++.
    device.adb("shell", "setprop", "debug.dil.theme", "light")
    im = wait_for(lambda i: near(i.getpixel(PANEL), rgb(LIGHT["surface"])))
    im.save(os.path.join(SHOTS, "dev-s1-light.png"))
    probe(im, "light", LIGHT, "setprop light")

    device.adb("shell", "setprop", "debug.dil.theme", "dark")
    im = wait_for(lambda i: near(i.getpixel(PANEL), rgb(DARK["surface"])))
    probe(im, "dark", DARK, "setprop dark")

    # From the page's own button, a handler writing Theme.dark.
    ok = press_until(*LIGHT_BUTTON, test=lambda i: near(i.getpixel(PANEL), rgb(LIGHT["surface"])))
    check(ok, "the Light button switches to light")
    probe(shot(), "light", LIGHT, "button light")
    ok = press_until(*LIGHT_BUTTON, test=lambda i: near(i.getpixel(PANEL), rgb(DARK["surface"])))
    check(ok, "the Dark button switches back")

    # A checkable Button draws Material's checked container once tapped.
    ok = press_until(CHECKABLE[0] + 150, CHECKABLE[1],
                     lambda i: near(i.getpixel(CHECKABLE), rgb(DARK["secondaryContainer"])))
    check(ok, "Checkable turns secondaryContainer when checked")
    shot("dev-s1-checked.png")

    device.adb("shell", "setprop", "debug.dil.theme", "none")
    print("%s" % ("all passed" if not failures else "%d failed" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
