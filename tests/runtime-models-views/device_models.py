#!/usr/bin/env python3
"""v9 stage 1 on the test device: the app's C++ address book inserts, removes,
moves and changes rows, and the models page follows.

    python tests/runtime-models-views/device_models.py

Starts the app afresh, opens the models page, presses the book's buttons and
reads the rows back from screenshots: how many there are, which stars are
filled, and whether the third row's name changed. MIUI drops some injected
presses, so a press whose effect does not show is made again. Sheets of what
was seen go to build/v9s1-device-*.png.

<serial>, 1080x2400 at scale 2.75: the book's buttons at y 694 (Add 100,
Remove 2nd 292, Rename 3rd 542, Last to top 780) and Reset at 112,798; row k's
centre at y 926 + 132k; its star at x 972.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import device_v9 as d  # noqa: E402

# v9 stage 3's "v9 notes" button wrapped the header onto a third row on this
# phone, which moved every page's content down by one row of buttons.
HEADER_SHIFT = 110

ROW0 = 926 + HEADER_SHIFT
PITCH = 132
STAR_X = 972
YELLOW = (0xf0, 0xc0, 0x40)
ROW_BG = ((0x26, 0x26, 0x30), (0x21, 0x21, 0x29))

BUTTONS = {
    "add": (100, 694 + HEADER_SHIFT),
    "remove": (292, 694 + HEADER_SHIFT),
    "rename": (542, 694 + HEADER_SHIFT),
    "rotate": (780, 694 + HEADER_SHIFT),
    "reset": (112, 798 + HEADER_SHIFT),
}


def rows(im):
    """How many contact rows, and each one's star as 1 filled or 0 not."""
    stars = ""
    for k in range(12):
        y = ROW0 + PITCH * k
        if y >= im.size[1] - 200:
            break
        bg = im.getpixel((60, y))
        if not any(d.near(bg, c, 12) for c in ROW_BG):
            break
        stars += "1" if d.near(im.getpixel((STAR_X, y)), YELLOW, 40) else "0"
    return stars


BASKET0 = 1650 + HEADER_SHIFT
BASKET_PITCH = 110
FRUIT = {"A": (0xe0, 0x5a, 0x5a), "K": (0x5a, 0xe0, 0x7a), "P": (0x9a, 0x5a, 0xe0),
         "F": (0xe0, 0xa0, 0x5a)}


def basket(im):
    """The basket's rows, by the colour of each one's square."""
    out = ""
    for k in range(6):
        px = im.getpixel((100, BASKET0 + BASKET_PITCH * k))
        hit = [n for n, c in FRUIT.items() if d.near(px, c, 30)]
        if not hit:
            break
        out += hit[0]
    return out


def press_basket(x, y, want, tries=4):
    got = ""
    for _ in range(tries):
        d.press(x, y)
        time.sleep(1.2)
        got = basket(d.shot())
        if got == want:
            return True, got
    return False, got


def name_crop(im, k):
    y = ROW0 + PITCH * k - 40
    return im.crop((60, y, 700, y + 50))


def act(what, want, tries=4):
    """Presses `what` until the rows read `want`."""
    x, y = BUTTONS[what]
    got = ""
    for _ in range(tries):
        d.press(x, y)
        time.sleep(1.2)
        got = rows(d.shot())
        if got == want:
            return True, got
    return False, got


def star(k, want, tries=4):
    got = ""
    for _ in range(tries):
        d.press(STAR_X, ROW0 + PITCH * k)
        time.sleep(1.2)
        got = rows(d.shot())
        if got == want:
            return True, got
    return False, got


def main():
    if not d.open_page("models"):
        return 1
    time.sleep(1.0)
    failures = 0

    def check(ok, what, got):
        nonlocal failures
        print(("PASS " if ok else "FAIL ") + what + " -> " + got)
        if not ok:
            failures += 1

    start = rows(d.shot())
    check(start == "10010", "the book as the app made it", start)

    ok, got = act("add", "010010")
    check(ok, "Add: a row at the top", got)
    d.shot().save("build/v9s1-device-add.png")

    ok, got = act("remove", "00010")
    check(ok, "Remove 2nd: Ada's row goes", got)

    ok, got = act("rotate", "00001")
    check(ok, "Last to top: Barbara moves up", got)

    ok, got = star(0, "10001")
    check(ok, "a star tapped on row 1 fills", got)

    before = name_crop(d.shot(), 2)
    renamed = False
    for _ in range(4):
        d.press(*BUTTONS["rename"])
        time.sleep(1.2)
        after = name_crop(d.shot(), 2)
        if after.tobytes() != before.tobytes():
            renamed = True
            break
    check(renamed, "Rename 3rd: row 3's name redrawn", rows(d.shot()))
    d.shot().save("build/v9s1-device-renamed.png")

    ok, got = act("reset", "10010")
    check(ok, "Reset: the book as it started", got)

    # The basket: a ListModel its handlers change. Tapping a row removes it
    # from inside the copy that goes away.
    got = basket(d.shot())
    check(got == "AKP", "the basket as its ListElements wrote it", got)
    ok, got = press_basket(400, BASKET0 + BASKET_PITCH, "AP")
    check(ok, "a tapped row takes itself out", got)
    ok, got = press_basket(132, 1998 + HEADER_SHIFT - BASKET_PITCH, "APF")
    check(ok, "Add figs appends a row", got)
    d.shot().save("build/v9s1-device-basket.png")

    print("\n%d failed" % failures if failures else "\nall passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
