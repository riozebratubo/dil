#!/usr/bin/env python3
"""v9 stage 6 on the test device: the "v9 scale" page.

    python tests/runtime-models-views/device_scale.py [flings]

Starts the app afresh and opens the page: 10,000 contacts in a ListView with the
current letter held at the top, reusing its copies, with add, remove and
displaced transitions. Reads what the page logs four times a second under
"dilscale": copies live, set aside and on their way out, section labels, rows,
where the content is, whether stress is on, the native heap in use, and how many
rows were inserted and removed.

Checks, in order:
  - "insert" and "remove" change the row count by one each;
  - with "stress" on -- a row inserted or removed in the middle of the view
    eleven times a second, three at a time every other time -- `flings` flings
    down and as many back up (default 15): the copies stay near a screenful, the
    rows stay near 10,000, and SurfaceFlinger's pacing over the flings shows no
    missed frame;
  - the native heap holds steady across the flings: the heap sampled in the
    last third of them is not above what it was in the first third by more than
    `HEAP_SLACK`;
  - with stress off again, nothing is left on its way out.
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

SCALE_BUTTON = ((770, 623), (688, 600))
INSERT, REMOVE, STRESS = (150, 752), (410, 752), (680, 752)
LIST_X = 540
HEAP_SLACK = 512 * 1024   # bytes


def rows():
    out = device.adb("logcat", "-d", "-s", "dilscale:I").stdout.decode("utf-8", "replace")
    got = []
    for line in out.splitlines():
        m = re.search(r"live (\d+) pooled (\d+) dying (\d+) labels (\d+) rows (\d+) top (-?\d+) stress (\d) "
                      r"heap (\d+) inserts (\d+) removes (\d+)", line)
        if m:
            v = [int(x) for x in m.groups()]
            got.append(dict(zip(("live", "pooled", "dying", "labels", "rows", "top", "stress", "heap",
                                 "inserts", "removes"), v)))
    return got


def latest(wait=1.0):
    time.sleep(wait)
    got = rows()
    return got[-1] if got else None


def tap(x, y):
    device.require_front()
    dv.press(x, y)


def main(argv):
    flings = int(argv[0]) if argv else 15
    dv.PAGES["scale"] = SCALE_BUTTON
    if not dv.open_page("scale"):
        return 1
    device.adb("logcat", "-c")
    ok = True

    start = latest(1.5)
    print("start:", start)
    good = bool(start) and start["rows"] == 10000 and start["stress"] == 0
    ok = ok and good

    tap(*INSERT)
    after_insert = latest(1.2)
    tap(*REMOVE)
    after_remove = latest(1.2)
    good = bool(after_insert and after_remove) and after_insert["rows"] == 10001 and after_remove["rows"] == 10000
    print("insert then remove: rows %s, %s -> %s" % (after_insert and after_insert["rows"],
                                                     after_remove and after_remove["rows"],
                                                     "PASS" if good else "FAIL"))
    ok = ok and good
    dv.shot().save("build/v9s6-device-start.png")

    # Stress on, and fling while it runs.
    tap(*STRESS)
    time.sleep(1.0)
    on = latest(0.5)
    good = bool(on) and on["stress"] == 1
    print("stress on -> %s" % ("PASS" if good else "FAIL"))
    ok = ok and good

    device.adb("logcat", "-c")
    layer = dn.latency_layer()
    if layer:
        device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency-clear", "'%s'" % layer)
    t0 = time.time()
    marks = []
    for i in range(flings * 2):
        device.require_front()
        down = i < flings
        a, b = (1950, 1050) if down else (1050, 1950)
        device.adb("shell", "input", "swipe", LIST_X, a, LIST_X, b, 70)
        if i in (3, flings + 3):
            time.sleep(0.2)
            dv.shot().save("build/v9s6-device-fling-%s.png" % ("down" if down else "up"))
        time.sleep(0.8)
        marks.append(time.time())
        if i == flings * 2 - 9 and layer:
            # The last eight flings, as the views page measures them.
            device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency-clear", "'%s'" % layer)
            t_last = time.time()
    pacing_last = dn.pacing(layer, time.time() - t_last) if layer else None
    took = time.time() - t0
    got = rows()

    most_live = max((r["live"] for r in got), default=0)
    most_pooled = max((r["pooled"] for r in got), default=0)
    most_dying = max((r["dying"] for r in got), default=0)
    most_labels = max((r["labels"] for r in got), default=0)
    counts = [r["rows"] for r in got]
    changes = (got[-1]["inserts"] + got[-1]["removes"]) - (got[0]["inserts"] + got[0]["removes"]) if got else 0
    furthest = max((r["top"] for r in got), default=0)
    third = max(1, len(got) // 3)
    heap_first = [r["heap"] for r in got[:third]]
    heap_last = [r["heap"] for r in got[-third:]]
    print("flinging with stress for %.0f s: %d samples; most copies live %d, set aside %d, on their way out %d, "
          "labels %d; rows %d..%d; %d rows changed; content reached %d px"
          % (took, len(got), most_live, most_pooled, most_dying, most_labels, min(counts, default=0),
             max(counts, default=0), changes, furthest))
    if heap_first and heap_last:
        print("native heap: first third %d..%d KB, last third %d..%d KB"
              % (min(heap_first) // 1024, max(heap_first) // 1024, min(heap_last) // 1024, max(heap_last) // 1024))
    print("pacing over the last eight flings:", pacing_last)

    good = 0 < most_live <= 24 and most_pooled <= 12 and changes > 100 and furthest > 20000
    good = good and all(9990 <= c <= 10010 for c in counts)
    print("copies bounded and rows followed -> %s" % ("PASS" if good else "FAIL"))
    ok = ok and good

    good = bool(pacing_last) and pacing_last["missed"] == 0
    print("no missed frame while flinging with stress -> %s" % ("PASS" if good else "FAIL"))
    ok = ok and good

    good = bool(heap_first and heap_last) and max(heap_last) <= max(heap_first) + HEAP_SLACK
    print("native heap holding steady -> %s" % ("PASS" if good else "FAIL"))
    ok = ok and good

    tap(*STRESS)
    off = latest(2.0)
    good = bool(off) and off["stress"] == 0 and off["dying"] == 0
    print("stress off: %s -> %s" % (off, "PASS" if good else "FAIL"))
    ok = ok and good
    dv.shot().save("build/v9s6-device-end.png")

    print("all passed" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
