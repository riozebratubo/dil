#!/usr/bin/env python3
"""v10 stage 4 on the test device: what opens over the screen.

    python tests/controls-core/device_overlay.py [--no-start]

Each check is made on a screenshot, so nothing depends on a control being at a
written-down pixel: the row of buttons that open these is found by its label
colours, and what says a popup is up is a block of the popup's own colour over
the page. Checked:

  * the Popup button opens a modal sheet, the screen behind it goes dim, and
    the back key closes it;
  * the Dialog button opens one with a title and two buttons, and Cancel
    closes it;
  * a drag from the left edge brings the Drawer in, and a press on the dimmed
    part puts it away;
  * the Menu button opens a menu under itself, and picking a row closes it.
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

POPUP  = (0x2b, 0x29, 0x30)   # surfaceContainerHigh: a Popup, a Dialog
MENU   = (0x21, 0x1f, 0x26)   # surfaceContainer: a Menu
DRAWER = (0x1d, 0x1b, 0x20)   # surfaceContainerLow: the Drawer's panel
PAGE   = (0x14, 0x12, 0x18)   # surface: the page behind everything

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


def near(a, b, tol=6):
    return max(abs(x - y) for x, y in zip(a, b)) <= tol


def press(x, y, ms=150, settle=1.2):
    device.require_front()
    device.adb("shell", "input", "swipe", int(x), int(y), int(x), int(y), ms)
    time.sleep(settle)


def swipe(x0, y0, x1, y1, ms=350, settle=1.2):
    device.require_front()
    device.adb("shell", "input", "swipe", int(x0), int(y0), int(x1), int(y1), ms)
    time.sleep(settle)


def count_of(im, colour, y_from=0, y_to=None, x_from=0, x_to=None, tol=6):
    n = 0
    for y in range(max(y_from, 0), min(y_to or im.height, im.height), 4):
        for x in range(max(x_from, 0), min(x_to or im.width, im.width), 4):
            if near(im.getpixel((x, y)), colour, tol):
                n += 1
    return n


# The four buttons that open these -- Popup, Dialog, Drawer, Menu -- found by
# their labels: a button's fill is the panel's own colour here, so the text is
# what stands out. The row wanted is the lowest one with four words spread
# across the page, which is that row and nothing else on it.
INK = (0xe6, 0xe0, 0xe9)   # onSurface: what a button's label is drawn in


# Where a colour runs widest on a line, as (x0, x1), or None: how a popup's own
# block is found once it is up.
def widest_run(im, colour, y, tol=6):
    best = None
    start = None
    for x in range(0, im.width, 4):
        if near(im.getpixel((x, y)), colour, tol):
            if start is None:
                start = x
        elif start is not None:
            if not best or x - start > best[1] - best[0]:
                best = (start, x)
            start = None
    if start is not None and (not best or im.width - start > best[1] - best[0]):
        best = (start, im.width)
    return best


# The words on one line, as (x0, x1) each: what a button or a menu row is found
# by, since their fills are the colour of what they sit on.
def words_on(im, y, tol=40):
    xs = [x for x in range(0, im.width, 4) if near(im.getpixel((x, y)), INK, tol)]
    if not xs:
        return []
    out = []
    start = prev = xs[0]
    for x in xs[1:]:
        if x - prev > 40:
            out.append((start, prev))
            start = x
        prev = x
    out.append((start, prev))
    return [w for w in out if w[1] - w[0] >= 40]


def find_row(im):
    best = None
    for y in range(600, im.height - 260, 4):
        xs = [x for x in range(0, im.width, 4) if near(im.getpixel((x, y)), INK, 40)]
        if not xs:
            continue
        words = []
        start = prev = xs[0]
        for x in xs[1:]:
            if x - prev > 40:
                words.append((start, prev))
                start = x
            prev = x
        words.append((start, prev))
        words = [w for w in words if w[1] - w[0] >= 40]
        if len(words) == 4 and words[-1][1] - words[0][0] > 500:
            best = (y, words)
    return best


def main():
    why = device_open.open_page("--no-start" not in sys.argv)
    if why:
        print(why)
        return 1
    device_open.scroll(4)
    time.sleep(0.8)

    im = shot("dev-s4-before.png")
    row = find_row(im)
    check(row is not None, "the row that opens them is on the page")
    if not row:
        return 1
    y, runs = row
    spots = [((a + b) // 2, y) for a, b in runs]
    print("      buttons at " + ", ".join("%d,%d" % s for s in spots))

    # ---- Popup -------------------------------------------------------------
    before = count_of(im, POPUP)
    page_before = count_of(im, PAGE)
    press(*spots[0])
    im = shot("dev-s4-popup.png")
    opened = count_of(im, POPUP)
    check(opened > before + 400, "the first button opens a popup (%d -> %d)" % (before, opened))
    # What is behind a modal popup is dimmed, so the page's own colour is
    # mostly gone from the screenshot.
    page_now = count_of(im, PAGE)
    check(page_now < page_before * 0.6,
          "the screen behind it is dimmed (%d -> %d)" % (page_before, page_now))
    device.adb("shell", "input", "keyevent", "KEYCODE_BACK")
    time.sleep(1.2)
    im = shot("dev-s4-popup-closed.png")
    check(count_of(im, POPUP) <= before + 400, "and the back key closes it")
    ok, what = device.in_front()
    check(ok, "...with the app still in front (%s)" % what)

    # ---- Dialog ------------------------------------------------------------
    press(*spots[1])
    im = shot("dev-s4-dialog.png")
    dialog = count_of(im, POPUP)
    check(dialog > before + 400, "the second opens a dialog (%d)" % dialog)
    # Where it is: the lines of its own colour. Its two buttons are the last
    # pair of words inside it, Cancel on the left and Delete on the right.
    rows = [yy for yy in range(0, im.height, 4)
            if count_of(im, POPUP, yy, yy + 4) > 40]
    check(len(rows) > 10, "which is a block of its own")
    if rows:
        top, bottom = rows[0], rows[-1]
        pair = None
        for yy in range(top, bottom, 4):
            w = words_on(im, yy)
            if len(w) == 2:
                pair = (yy, w)
        check(pair is not None, "with two buttons along the bottom of it")
        if pair:
            yy, w = pair
            press((w[0][0] + w[0][1]) // 2, yy)      # Cancel
            im = shot("dev-s4-dialog-closed.png")
            check(count_of(im, POPUP) <= before + 400, "and a button in it closes it")

    # ---- Drawer ------------------------------------------------------------
    im = shot()
    shut = count_of(im, DRAWER, x_to=im.width // 3)
    swipe(6, 1400, 700, 1400, 450)
    time.sleep(0.8)
    im = shot("dev-s4-drawer.png")
    inn = count_of(im, DRAWER, x_to=im.width // 3)
    check(inn > shut + 400, "a drag from the left edge brings the drawer in (%d -> %d)"
          % (shut, inn))
    press(im.width - 60, 1400)
    im = shot("dev-s4-drawer-closed.png")
    check(count_of(im, DRAWER, x_to=im.width // 3) <= shut + 400,
          "and a press on what it dims puts it away")

    # ---- Menu --------------------------------------------------------------
    # It opens under the button it is written in, or over it when there is no
    # room below -- which on this page is what happens, since the button is
    # near the bottom. Either way it is a block of the menu's own colour, told
    # apart from the page's containers by an exact match.
    im = shot()
    before_menu = count_of(im, MENU, 400, im.height - 200, tol=2)
    press(*spots[3])
    im = shot("dev-s4-menu.png")
    opened = count_of(im, MENU, 400, im.height - 200, tol=2)
    check(opened > before_menu + 200, "the last button opens a menu (%d -> %d)"
          % (before_menu, opened))

    # Its first row: the first line of the block, plus half a row.
    block = None
    for yy in range(400, im.height - 200, 4):
        run = widest_run(im, MENU, yy, tol=2)
        if run and run[1] - run[0] > 150:
            block = (yy, run)
            break
    check(block is not None, "which is a block of its own")
    if block:
        yy, run = block
        press((run[0] + run[1]) // 2, yy + 60)
        im = shot("dev-s4-menu-closed.png")
        check(count_of(im, MENU, 400, im.height - 200, tol=2) <= before_menu + 200,
              "and picking a row closes it")

    print("%s" % ("all passed" if not failures else "%d failed" % failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
