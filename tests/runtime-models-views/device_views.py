#!/usr/bin/env python3
"""v9 stage 4 on the test device: the views page.

    python tests/runtime-models-views/device_views.py [flings]

Starts the app afresh and opens the "v9 views" page: 2,000 cities in a ListView
with each country's label held at the top. Flings the list `flings` times
(default 12) each way, screenshotting while it coasts, and reads what the page
logs four times a second under "dilviews": copies live and pooled, section
labels, where the content is, and the section at the top. Then presses "end" and
"middle" and checks the section there. Frame pacing is read from
SurfaceFlinger across the last flings.

Reports: the most copies the list ever held (it should stay near a screenful,
however far it went), how often the top of the list showed a label while
moving, and the sections seen.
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

VIEWS_BUTTON = ((335, 623), (258, 600))
TOP, MIDDLE, END = (130, 752), (362, 752), (594, 752)
LIST_X = 540
LIST_TOP = 832
LABEL = (0x3a, 0x2f, 0x5a)


def rows():
    out = device.adb("logcat", "-d", "-s", "dilviews:I").stdout.decode("utf-8", "replace")
    got = []
    for line in out.splitlines():
        m = re.search(r"live (\d+) pooled (\d+) labels (\d+) top (-?\d+) section (.*)$", line)
        if m:
            got.append((int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)),
                        m.group(5).strip()))
    return got


def label_on_top(img):
    """Whether the band at the list's top is a section label."""
    hits = 0
    for y in range(LIST_TOP + 8, LIST_TOP + 60, 8):
        if dv.near(img.getpixel((60, y)), LABEL, 20):
            hits += 1
    return hits >= 3


def main(argv):
    flings = int(argv[0]) if argv else 12
    dv.PAGES["views"] = VIEWS_BUTTON
    if not dv.open_page("views"):
        return 1
    device.adb("logcat", "-c")
    time.sleep(1.0)

    layer = dn.latency_layer()
    shots_with_label = 0
    shots = 0
    start = None
    for i in range(flings * 2):
        device.require_front()
        down = i < flings
        a, b = (1750, 950) if down else (950, 1750)
        if i == flings * 2 - 8 and layer:
            device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency-clear", "'%s'" % layer)
            start = time.time()
        device.adb("shell", "input", "swipe", LIST_X, a, LIST_X, b, 70)
        time.sleep(0.12)
        img = dv.shot()
        shots += 1
        if label_on_top(img):
            shots_with_label += 1
        if i == 3:
            img.save("build/v9s4-device-views-fling.png")
        time.sleep(0.9)
    pacing = dn.pacing(layer, time.time() - start) if layer and start else None
    time.sleep(1.5)

    got = rows()
    most_live = max((r[0] for r in got), default=0)
    most_pooled = max((r[1] for r in got), default=0)
    most_labels = max((r[2] for r in got), default=0)
    furthest = max((r[3] for r in got), default=0)
    sections = sorted({r[4] for r in got})
    print("logged %d samples: most live copies %d, pooled %d, labels %d; content reached %d dp"
          % (len(got), most_live, most_pooled, most_labels, furthest))
    print("sections at the top while flinging: %s" % ", ".join(sections))
    print("a label at the list's top in %d of %d screenshots taken while coasting"
          % (shots_with_label, shots))
    print("pacing over the last flings:", pacing)

    ok = True
    ok = ok and 0 < most_live <= 16
    ok = ok and len(sections) >= 3

    for name, at, want in (("end", END, ("Country Z",)), ("middle", MIDDLE, ("Country M", "Country N")),
                           ("top", TOP, ("Country A",))):
        dv.press(*at)
        time.sleep(1.5)
        last = rows()[-1] if rows() else None
        img = dv.shot()
        if name == "end":
            img.save("build/v9s4-device-views-end.png")
        shown = last[4] if last else "?"
        good = shown in want and label_on_top(img)
        print("%s: section at the top %s, label drawn there %s -> %s"
              % (name, shown, label_on_top(img), "PASS" if good else "FAIL"))
        ok = ok and good
    print("all passed" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
