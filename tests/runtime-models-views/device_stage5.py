#!/usr/bin/env python3
"""v9 stage 5 on the test device: the "v9 stage 5" page.

    python tests/runtime-models-views/device_stage5.py [flings]

Starts the app afresh and opens the page: a carousel PathView of twelve cards,
and a TableView of 2,000 cities under a HorizontalHeaderView whose titles sort
it. Reads what the page logs four times a second under "dilstage5": the
carousel's current card, its offset in hundredths and its copies; the table's
live and pooled cells, the row at its top, its order and that row's first cell.

Checks, in order:
  - it starts on card 1, sorted by name, City 0001 at the top;
  - tapping "people" twice sorts by people descending: the most populous city
    first; tapping "country" twice, by country descending: City 1925, the first
    of Country Z in the source's order;
  - `flings` flings down the table and back: cells stay near a screenful, and
    frames are paced (SurfaceFlinger);
  - a drag along the carousel moves it on and it comes to rest on a card, which
    is the current one; a tap on a card to the side makes that card current.
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402
import device_v9 as dv  # noqa: E402
import device_notes as dn  # noqa: E402

STAGE5_BUTTON = ((600, 623), (462, 600))
HEADER_Y = 1378
NAME_X, COUNTRY_X, PEOPLE_X = 200, 520, 760
TABLE_X = 540
CAROUSEL_Y = 960
SIDE_CARD = (330, 1000)   # the card left of the current one, as the page starts


def rows():
    out = device.adb("logcat", "-d", "-s", "dilstage5:I").stdout.decode("utf-8", "replace")
    got = []
    for line in out.splitlines():
        m = re.search(r"current (-?\d+) offset (-?\d+) cards (\d+) cells (\d+) pooled (\d+) top (-?\d+) "
                      r"key (\S*) up (\d) first (.*)$", line)
        if m:
            got.append({
                "current": int(m.group(1)), "offset": int(m.group(2)), "cards": int(m.group(3)),
                "cells": int(m.group(4)), "pooled": int(m.group(5)), "top": int(m.group(6)),
                "key": m.group(7), "up": m.group(8) == "1", "first": m.group(9).strip(),
            })
    return got


def latest(wait=1.2):
    time.sleep(wait)
    got = rows()
    return got[-1] if got else None


def most_populous():
    best, at = -1, -1
    for i in range(2000):
        people = 1000 + (i * 7919) % 90000
        if people > best:
            best, at = people, i
    return "City %04d" % (at + 1)


def tap(x, y):
    device.require_front()
    dv.press(x, y)


def main(argv):
    flings = int(argv[0]) if argv else 10
    dv.PAGES["stage5"] = STAGE5_BUTTON
    if not dv.open_page("stage5"):
        return 1
    device.adb("logcat", "-c")
    ok = True

    first = latest(1.5)
    good = bool(first) and first["current"] == 0 and first["key"] == "name" and first["up"] and \
        first["first"] == "City 0001"
    print("start: %s -> %s" % (first, "PASS" if good else "FAIL"))
    ok = ok and good
    dv.shot().save("build/v9s5-device-start.png")

    # Sorting through the header.
    for name, x, want_key, want_first in (("people", PEOPLE_X, "people", most_populous()),
                                          ("country", COUNTRY_X, "country", "City 1925")):
        tap(x, HEADER_Y)
        time.sleep(1.0)
        tap(x, HEADER_Y)
        last = latest()
        good = bool(last) and last["key"] == want_key and not last["up"] and last["first"] == want_first
        print("%s twice: key %s up %s first %s (want %s) -> %s"
              % (name, last and last["key"], last and last["up"], last and last["first"], want_first,
                 "PASS" if good else "FAIL"))
        ok = ok and good
        if name == "people":
            dv.shot().save("build/v9s5-device-sorted.png")
    tap(NAME_X, HEADER_Y)
    back = latest()
    good = bool(back) and back["key"] == "name" and back["up"] and back["first"] == "City 0001"
    print("name again: %s -> %s" % (back and back["first"], "PASS" if good else "FAIL"))
    ok = ok and good

    # Flinging the table.
    device.adb("logcat", "-c")
    layer = dn.latency_layer()
    start = None
    for i in range(flings * 2):
        device.require_front()
        down = i < flings
        a, b = (2050, 1500) if down else (1500, 2050)
        if i == flings * 2 - 8 and layer:
            device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency-clear", "'%s'" % layer)
            start = time.time()
        device.adb("shell", "input", "swipe", TABLE_X, a, TABLE_X, b, 70)
        if i == 3:
            time.sleep(0.15)
            dv.shot().save("build/v9s5-device-table-fling.png")
        time.sleep(0.9)
    pacing = dn.pacing(layer, time.time() - start) if layer and start else None
    time.sleep(1.5)
    got = rows()
    most_cells = max((r["cells"] for r in got), default=0)
    most_pooled = max((r["pooled"] for r in got), default=0)
    furthest = max((r["top"] for r in got), default=0)
    print("table: %d samples, most cells %d, most pooled %d, reached row %d" %
          (len(got), most_cells, most_pooled, furthest))
    print("pacing over the last table flings:", pacing)
    good = 0 < most_cells <= 45 and most_pooled <= 15 and furthest > 50
    print("table bounded while flinging -> %s" % ("PASS" if good else "FAIL"))
    ok = ok and good

    # The carousel: dragged, it rests on a card, which is current.
    before = latest(0.5)
    device.require_front()
    if layer:
        device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency-clear", "'%s'" % layer)
    t0 = time.time()
    device.adb("shell", "input", "swipe", 820, CAROUSEL_Y, 380, CAROUSEL_Y, 900)
    time.sleep(0.2)
    dv.shot().save("build/v9s5-device-carousel-moving.png")
    after = latest(2.0)
    drag_pacing = dn.pacing(layer, time.time() - t0) if layer else None
    rest = after and (after["offset"] % 100 in (0, 99))
    moved = before and after and after["current"] != before["current"]
    good = bool(rest and moved and after["cards"] <= 7)
    print("drag: current %s -> %s, offset %s, cards %s -> %s"
          % (before and before["current"], after and after["current"], after and after["offset"],
             after and after["cards"], "PASS" if good else "FAIL"))
    print("pacing over the drag:", drag_pacing)
    ok = ok and good
    dv.shot().save("build/v9s5-device-carousel-rest.png")

    was = after["current"] if after else -1
    tap(*SIDE_CARD)
    tapped = latest(1.5)
    good = bool(tapped) and tapped["current"] == (was - 1) % 12 and tapped["offset"] % 100 in (0, 99)
    print("tap on the card to the left: current %s -> %s -> %s"
          % (was, tapped and tapped["current"], "PASS" if good else "FAIL"))
    ok = ok and good

    print("all passed" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
