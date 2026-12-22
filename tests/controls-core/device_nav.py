#!/usr/bin/env python3
"""v10 stage 5 on the test device: the navigation containers.

    python tests/controls-core/device_nav.py [--no-start]

Everything is found on the screenshot rather than written down, the way
device_overlay.py finds its row of buttons: the TabBar's three labels are
found as a row of three ink-coloured words, and everything else -- the
indicator under them, the SwipeView's page, the PageIndicator's dots, the
StackView's button, the SplitView's handle -- is worked out from there or
found by its own colour. Checked:

  * tapping a tab slides the SwipeView to that page and moves the indicator
    and the dots with it;
  * dragging the SwipeView turns the page and moves the tab bar and the dots
    to match -- neither one is bound to the other, so this is the two of
    them staying in step, not one leading the other around;
  * the StackView's button pushes a second page in, and the back key pops it
    back, with the app still in front;
  * dragging the SplitView's handle gives one pane room and takes it from
    the other.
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

INK      = (0xe6, 0xe0, 0xe9)   # onSurface: a tab's label, a button's label
ACCENT   = (0xd0, 0xbc, 0xff)   # primary: the selected tab, its indicator, a dot
DOT      = (0x5d, 0x59, 0x61)  # a page indicator's dot, unselected -- onSurfaceVariant @ 0.4 over the page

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


def near(a, b, tol=16):
    return max(abs(x - y) for x, y in zip(a, b)) <= tol


def tap(x, y, ms=150, settle=1.0):
    device.require_front()
    device.adb("shell", "input", "swipe", int(x), int(y), int(x), int(y), ms)
    time.sleep(settle)


def swipe(x0, y0, x1, y1, ms=350, settle=1.0):
    device.require_front()
    device.adb("shell", "input", "swipe", int(x0), int(y0), int(x1), int(y1), ms)
    time.sleep(settle)


# Runs of ink-coloured pixels on one row, each at least 30 px wide: the words
# on a line, as device_overlay.py's words_on() finds a button's label.
def words_on(im, y, colour=INK, tol=40, min_w=30):
    xs = [x for x in range(0, im.width, 3) if near(im.getpixel((x, y)), colour, tol)]
    if not xs:
        return []
    out = []
    start = prev = xs[0]
    for x in xs[1:]:
        if x - prev > 30:
            out.append((start, prev))
            start = x
        prev = x
    out.append((start, prev))
    return [w for w in out if w[1] - w[0] >= min_w]


# The TabBar: three roughly equal-width labels in a row, INK or ACCENT
# (whichever is selected), spread across most of the width.
def find_tab_row(im):
    for y in range(0, im.height, 3):
        for colour in (INK, ACCENT):
            words = words_on(im, y, colour, tol=30, min_w=25)
            if len(words) >= 1:
                # A tab row has three words at this y in *either* colour
                # together, one selected and two not.
                all_words = sorted(words_on(im, y, INK, 30, 25) + words_on(im, y, ACCENT, 30, 25))
                if len(all_words) == 3 and all_words[-1][1] - all_words[0][0] > im.width * 0.5:
                    return y, all_words
    return None


# The thin bar under the current tab: an ACCENT-coloured run a few pixels
# tall, one tab wide, just below the labels.
def find_indicator(im, tab_y, row_x0, row_x1):
    width = row_x1 - row_x0
    for y in range(tab_y + 10, tab_y + 120, 2):
        run = words_on(im, y, ACCENT, tol=20, min_w=int(width / 3 * 0.5))
        if run:
            return y, run[0]
    return None


# The PageIndicator: a short row of small round dots -- one ACCENT, the rest
# DOT -- centred somewhere below the SwipeView.
def find_dots(im, y_from, y_to):
    for y in range(y_from, y_to, 2):
        acc = words_on(im, y, ACCENT, tol=20, min_w=6)
        dim = words_on(im, y, DOT, tol=16, min_w=6)
        all_dots = sorted(acc + dim)
        if len(all_dots) == 3 and all(w[1] - w[0] < 30 for w in all_dots):
            current = 0
            for i, w in enumerate(all_dots):
                if any(a[0] <= w[0] <= a[1] for a in acc):
                    current = i
            return y, all_dots, current
    return None


def main():
    why = device_open.open_page("--no-start" not in sys.argv)
    if why:
        print(why)
        return 1
    device_open.scroll(10)
    time.sleep(0.8)

    im = shot("dev-s5-before.png")
    row = find_tab_row(im)
    check(row is not None, "the TabBar's three tabs are on the page")
    if not row:
        return 1
    tab_y, words = row
    mids = [(a + b) // 2 for a, b in words]
    print("      tabs at y=%d, x=%s" % (tab_y, mids))

    ind = find_indicator(im, tab_y, words[0][0], words[-1][1])
    check(ind is not None, "the indicator is under a tab")
    ind_y = ind[0] if ind else tab_y + 40

    dots_before = find_dots(im, tab_y + 60, tab_y + 400)
    check(dots_before is not None, "the PageIndicator's dots are below it")
    if not dots_before:
        return 1
    dots_y = dots_before[0]

    # ---- a tab tap moves the SwipeView, the indicator and the dots --------
    tap(mids[1], tab_y)
    im = shot("dev-s5-tab-sent.png")
    ind2 = find_indicator(im, tab_y, words[0][0], words[-1][1])
    check(ind2 is not None and ind2[1][0] > ind[1][0] + 20,
          "tapping the second tab moves the indicator right")
    dots = find_dots(im, tab_y + 60, tab_y + 400)
    check(dots is not None and dots[2] == 1, "and the dots move to the second page")

    # ---- dragging the SwipeView turns the page, and the tab bar follows ---
    swipe(im.width * 0.85, ind_y + 90, im.width * 0.15, ind_y + 90, 260)
    im = shot("dev-s5-swiped.png")
    ind3 = find_indicator(im, tab_y, words[0][0], words[-1][1])
    check(ind3 is not None and ind3[1][0] > ind2[1][0] + 20,
          "dragging the SwipeView moves the tab bar's indicator on again")
    dots = find_dots(im, tab_y + 60, tab_y + 400)
    check(dots is not None and dots[2] == 2, "and the dots move to the third page")

    # ---- the StackView pushes and the back key pops -----------------------
    open_row = None
    for y in range(dots_y + 20, dots_y + 400, 3):
        w = words_on(im, y, ACCENT, tol=40, min_w=60)
        if len(w) == 1 and w[0][1] - w[0][0] > 150:
            open_row = (y, w[0])
            break
    check(open_row is not None, "the StackView's button is below the dots")
    if open_row:
        y, (x0, x1) = open_row
        before = shot()
        tap((x0 + x1) // 2, y)
        after = shot("dev-s5-pushed.png")
        # A second, narrower button -- Back -- appears at the row's right,
        # where the wide "Open detail" button was not.
        back_words = words_on(after, y, ACCENT, tol=40, min_w=40)
        check(len(back_words) >= 1 and back_words[-1][1] > x1 - 40,
              "pushing shows a page with its own button")
        device.adb("shell", "input", "keyevent", "KEYCODE_BACK")
        time.sleep(1.0)
        back = shot("dev-s5-popped.png")
        restored = words_on(back, y, ACCENT, tol=40, min_w=150)
        check(len(restored) == 1, "the back key pops it back")
        ok, what = device.in_front()
        check(ok, "...with the app still in front (%s)" % what)

    # ---- the SplitView's handle is dragged -------------------------------
    # A real vertical line, not one antialiased text pixel that happens to
    # land on the same colour: it has to still be there ten rows down.
    handle = None
    for y in range(dots_y + 300, min(dots_y + 900, im.height - 60), 4):
        run = words_on(im, y, (0x49, 0x45, 0x4f), tol=10, min_w=4)
        run = [w for w in run if w[1] - w[0] < 28]
        if len(run) != 1:
            continue
        below = words_on(im, y + 40, (0x49, 0x45, 0x4f), tol=10, min_w=4)
        below = [w for w in below if w[1] - w[0] < 28 and abs((w[0] + w[1]) // 2 -
                 (run[0][0] + run[0][1]) // 2) < 10]
        if below:
            handle = (y, run[0])
            break
    check(handle is not None, "the SplitView's handle is found by its colour")
    if handle:
        y, (hx0, hx1) = handle
        hx = (hx0 + hx1) // 2
        swipe(hx, y, hx + 150, y, 500)
        moved = shot("dev-s5-split-dragged.png")
        run2 = words_on(moved, y, (0x49, 0x45, 0x4f), tol=10, min_w=4)
        run2 = [w for w in run2 if w[1] - w[0] < 28]
        check(len(run2) == 1 and (run2[0][0] + run2[0][1]) // 2 > hx + 60,
              "dragging the handle moves it")

    print("all passed" if failures == 0 else "%d failed" % failures)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
