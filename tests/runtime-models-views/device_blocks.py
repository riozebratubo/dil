#!/usr/bin/env python3
"""v9 stage 2 on the test device: the bottom of the models page -- the basket as
rows of dots (a block inside a block, and an if), a Loader switching between two
Components, and an Instantiator's Timers.

    python tests/runtime-models-views/device_blocks.py

Starts the app afresh, opens the models page and scrolls to its end. Reads the
dots back from screenshots by colour: one run of a colour per dot along each
row. Taps Apples' square in the basket list above twice (3 -> 5 dots), switches
the card, starts the beats and checks their label changes. Sheets go to
build/v9s2-device-*.png. <serial> at scale 2.75.
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
import device_v9 as d  # noqa: E402

FRUIT = {"A": (0xe0, 0x5a, 0x5a), "K": (0x5a, 0xe0, 0x7a), "P": (0x9a, 0x5a, 0xe0)}
PURPLE = (0x7a, 0x5a, 0xf0)
SHORT_CARD = (0x2a, 0x2a, 0x34)
LONG_CARD = (0x3a, 0x2f, 0x5a)


def swipe_up():
    d.device.adb("shell", "input", "swipe", 540, 1900, 540, 500, 300)


def dot_rows(im):
    """Each basket row's dots: {fruit: (y, count)} for the rows of dots, found
    as runs of a fruit's colour right of the name column."""
    w, h = im.size
    out = {}
    for y in range(300, h - 250, 3):
        for name, colour in FRUIT.items():
            runs, inside = 0, False
            for x in range(200, 1000, 2):
                hit = d.near(im.getpixel((x, y)), colour, 24)
                if hit and not inside:
                    runs += 1
                inside = hit
            if runs >= 1 and (name not in out or runs > out[name][1]):
                out[name] = (y, runs)
    return out


def squares(im):
    """The basket list's squares, at the left: {fruit: y}."""
    out = {}
    for y in range(300, im.size[1] - 250, 4):
        for name, colour in FRUIT.items():
            if name not in out and d.near(im.getpixel((110, y)), colour, 20) and \
                    d.near(im.getpixel((90, y)), colour, 20):
                out[name] = y + 20
    return out


def find_button(im, y0, y1, x0=40, x1=1040):
    """The first purple button in a band: its left edge and centre y."""
    for y in range(y0, y1, 4):
        for x in range(x0, x1, 4):
            if d.near(im.getpixel((x, y)), PURPLE, 20):
                return x, y
    return None


def main():
    if not d.open_page("models"):
        return 1
    for _ in range(4):
        swipe_up()
        time.sleep(0.8)
    time.sleep(1.0)
    failures = 0

    def check(ok, what):
        nonlocal failures
        print(("PASS " if ok else "FAIL ") + what)
        if not ok:
            failures += 1

    im = d.shot()
    im.save("build/v9s2-device-start.png")
    rows = dot_rows(im)
    got = {k: v[1] for k, v in rows.items()}
    check(got == {"A": 3, "K": 5, "P": 2}, "the dots start as the basket's amounts: %s" % got)

    sq = squares(im)
    check("A" in sq, "Apples' square is on screen: %s" % sq)
    if "A" not in sq:
        return 1
    for want in (4, 5):
        for _ in range(4):
            d.press(110, sq["A"])
            time.sleep(1.2)
            now = {k: v[1] for k, v in dot_rows(d.shot()).items()}
            if now.get("A") == want:
                break
        check(now.get("A") == want, "a tap on Apples' square: %d dots (%s)" % (want, now))

    # The card: the Loader's element sits below the Long card / Beats row.
    im = d.shot()
    rows = dot_rows(im)
    below = max(v[0] for v in rows.values()) + 40
    btn = find_button(im, below, im.size[1] - 250)
    check(btn is not None, "the Long card button is below the dots")
    if btn is None:
        return 1
    bx, by = btn
    card_y = by + 150
    was = im.getpixel((200, card_y))
    check(d.near(was, SHORT_CARD, 12), "the short card is shown: %s" % (was,))
    for _ in range(4):
        d.press(bx + 60, by + 10)
        time.sleep(1.2)
        now = d.shot().getpixel((200, card_y))
        if d.near(now, LONG_CARD, 12):
            break
    check(d.near(now, LONG_CARD, 12), "Long card: the Loader made the other Component: %s" % (now,))
    d.shot().save("build/v9s2-device-long.png")

    # The beats: the second button in the row; their label is below the card,
    # which the longer card has pushed off the end, so scroll there again.
    for _ in range(2):
        swipe_up()
        time.sleep(0.8)
    time.sleep(1.0)
    im = d.shot()
    rows = dot_rows(im)
    below = max(v[0] for v in rows.values()) + 40
    bx, by = find_button(im, below, im.size[1] - 250)
    y = by + 150
    while y < im.size[1] - 1 and d.near(im.getpixel((900, y)), LONG_CARD, 12):   # right of its text
        y += 2
    label = (40, y + 10, 600, y + 100)
    beats = find_button(im, by, by + 80, bx + 240)
    check(beats is not None, "the Beats button")
    if beats is None:
        return 1

    def right_edge(img):
        x = beats[0]
        while x < img.size[0] - 1 and d.near(img.getpixel((x, beats[1] + 10)), PURPLE, 20):
            x += 1
        return x

    narrow = right_edge(im)
    toggled = False
    for _ in range(4):
        d.press(beats[0] + 40, beats[1] + 10)
        time.sleep(1.5)
        if right_edge(d.shot()) > narrow + 20:   # "Stop beats" is wider than "Beats"
            toggled = True
            break
    check(toggled, "Beats pressed: the button now reads Stop beats")
    a = d.shot().crop(label).tobytes()
    time.sleep(1.5)
    b = d.shot().crop(label).tobytes()
    check(a != b, "the Instantiator's timers count while nobody holds them")
    d.shot().save("build/v9s2-device-beats.png")

    print("\n%d failed" % failures if failures else "\nall passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
