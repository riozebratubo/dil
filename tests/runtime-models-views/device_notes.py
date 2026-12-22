#!/usr/bin/env python3
"""v9 stage 3 on the test device: the notes board.

    python tests/runtime-models-views/device_notes.py [cycles]

Starts the app afresh, opens the "v9 notes" page, and runs `cycles` (default 3)
of: "+10" pressed until the board holds 100 notes, then the first note's close
button pressed until it holds none. What the board holds is read from logcat:
the page logs, under the tag "dilnotes", each change of the count its label is
bound to, beside what the NoteCard pool says it has made and dropped. After each
half of a cycle the label is cropped from a screenshot, and the app's memory is
read from `dumpsys meminfo`. Frame pacing is read from SurfaceFlinger while the
100 notes are scrolled, and while notes are being closed.

Presses are zero-length swipes, since `input tap` does not register with this
app, and MIUI drops some injected presses, so each step presses until logcat
shows the count it expects. Screenshots go to build/v9s3-device-*.png.
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "runtime-input"))
import device  # noqa: E402
import device_v9 as dv  # noqa: E402

NOTES_BUTTON = ((133, 622), (56, 600))   # the page's button, and a point in its padding
PLUS_TEN     = (329, 753)
LABEL_BOX    = (570, 710, 1000, 800)
FIRST_CLOSE  = None   # found from a screenshot once the first note exists
SCROLL_X     = 540
INT64_MAX    = 9223372036854775807


def logcat_counts():
    out = device.adb("logcat", "-d", "-s", "dilnotes:I").stdout.decode("utf-8", "replace")
    rows = []
    for line in out.splitlines():
        m = re.search(r"shown (\d+) live (-?\d+) made (\d+) dropped (\d+) allocated (\d+)", line)
        if m:
            rows.append(tuple(int(g) for g in m.groups()))
    return rows


def last_count():
    rows = logcat_counts()
    return rows[-1] if rows else (0, 0, 0, 0, 0)


def meminfo():
    out = device.adb("shell", "dumpsys", "meminfo", device.APP).stdout.decode("utf-8", "replace")
    native = re.search(r"^\s*Native Heap\s+(\d+)\s+\d+\s+\d+\s+\d+\s+\d+\s+(\d+)\s+(\d+)\s+(\d+)", out, re.M)
    total = re.search(r"TOTAL PSS:\s+(\d+)", out)
    return {
        "pss_kb": int(total.group(1)) if total else -1,
        "native_pss_kb": int(native.group(1)) if native else -1,
        "native_alloc_kb": int(native.group(3)) if native else -1,
    }


def find_first_close(img):
    """The first note's close button: the dark circle inside the first card,
    whose tint is one of the three the page uses."""
    tints = [(0x3a, 0x2f, 0x5a), (0x4a, 0x3a, 0x2f), (0x2f, 0x4a, 0x5a)]
    for y in range(800, 1100):
        for x in range(30, 400):
            if any(dv.near(img.getpixel((x, y)), t, 12) for t in tints):
                # The card's top-left; its close button is at (72+14, 8+14) dp.
                s = 2.75
                return (int(x + 86 * s), int(y + 22 * s))
    return None


def press_until_count(x, y, want, check, tries=200, wait=0.45):
    """Presses until `check(shown)` holds, and returns how many presses it took."""
    presses = 0
    for _ in range(tries):
        shown = last_count()[0]
        if check(shown):
            return presses, shown
        dv.press(x, y, 90)
        presses += 1
        time.sleep(wait)
    return presses, last_count()[0]


def latency_layer():
    names = []
    out = device.adb("shell", "dumpsys", "SurfaceFlinger", "--list").stdout.decode("utf-8", "replace")
    app = device.APP + "/android.app.NativeActivity"
    for line in out.splitlines():
        m = re.search(r"(" + re.escape(app) + r"#(\d+))", line)
        if m:
            names.append((int(m.group(2)), m.group(1)))
    return max(names)[1] if names else None


def pacing(layer, took):
    out = device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency", "'%s'" % layer).stdout.decode()
    lines = [l.strip() for l in out.split("\n") if l.strip()]
    if not lines:
        return None
    period = int(lines[0])
    present = []
    for l in lines[1:]:
        parts = l.split()
        if len(parts) != 3 or not all(q.lstrip("-").isdigit() for q in parts):
            continue
        actual = int(parts[1])
        if actual in (0, INT64_MAX):
            continue
        present.append(actual)
    present.sort()
    cutoff = present[-1] - int(took * 1e9) if present else 0
    present = [p for p in present if p >= cutoff]
    gaps = sorted((b - a) / 1e6 for a, b in zip(present, present[1:]))
    if not gaps:
        return None
    refresh = period / 1e6
    return {
        "refresh_ms": round(refresh, 2),
        "frames": len(present),
        "median_ms": round(gaps[len(gaps) // 2], 2),
        "worst_ms": round(gaps[-1], 2),
        "missed": sum(1 for g in gaps if g > refresh * 1.5),
    }


def main(argv):
    cycles = int(argv[0]) if argv else 3
    if not dv.open_page.__defaults__:
        pass
    dv.PAGES["notes"] = NOTES_BUTTON
    if not dv.open_page("notes"):
        return 1
    device.adb("logcat", "-c")
    time.sleep(1.0)
    before = meminfo()
    print("baseline          ", before)

    global FIRST_CLOSE
    report = []
    for cycle in range(1, cycles + 1):
        device.require_front()
        n, shown = press_until_count(*PLUS_TEN, 100, lambda s: s >= 100, tries=40, wait=0.6)
        time.sleep(1.0)
        row = last_count()
        img = dv.shot()
        img.crop(LABEL_BOX).save("build/v9s3-device-label-%d-full.png" % cycle)
        if cycle == 1:
            img.save("build/v9s3-device-notes-100.png")
        full = meminfo()
        print("cycle %d: +10 pressed %d times -> shown %d, pool live %d (made %d, dropped %d, allocated %d)"
              % (cycle, n, row[0], row[1], row[2], row[3], row[4]))
        print("  after creating  ", full)

        if cycle == cycles:
            layer = latency_layer()
            if layer:
                device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency-clear", "'%s'" % layer)
                start = time.time()
                for i in range(6):
                    a, b = (1900, 1100) if i % 2 == 0 else (1100, 1900)
                    device.adb("shell", "input", "swipe", SCROLL_X, a, SCROLL_X, b, 120)
                    time.sleep(0.35)
                time.sleep(0.5)
                print("  pacing, scrolling 100 notes:", pacing(layer, time.time() - start))
                device.adb("shell", "input", "swipe", SCROLL_X, 1100, SCROLL_X, 2200, 80)
                time.sleep(0.6)
                device.adb("shell", "input", "swipe", SCROLL_X, 1100, SCROLL_X, 2200, 80)
                time.sleep(1.5)

        if FIRST_CLOSE is None:
            FIRST_CLOSE = find_first_close(dv.shot())
            print("  first close button at", FIRST_CLOSE)
            if FIRST_CLOSE is None:
                return 1

        layer = latency_layer() if cycle == cycles else None
        if layer:
            device.adb("shell", "dumpsys", "SurfaceFlinger", "--latency-clear", "'%s'" % layer)
        start = time.time()
        n, shown = press_until_count(*FIRST_CLOSE, 0, lambda s: s == 0, tries=400, wait=0.3)
        took = time.time() - start
        time.sleep(1.0)
        row = last_count()
        img = dv.shot()
        img.crop(LABEL_BOX).save("build/v9s3-device-label-%d-empty.png" % cycle)
        empty = meminfo()
        print("cycle %d: close pressed %d times in %.1f s -> shown %d, pool live %d (made %d, dropped %d, allocated %d)"
              % (cycle, n, took, row[0], row[1], row[2], row[3], row[4]))
        print("  after destroying", empty)
        if layer:
            print("  pacing, the last 128 frames while closing notes:", pacing(layer, min(took, 2.0)))
        report.append((cycle, full, empty, row))

    rows = logcat_counts()
    mismatched = [r for r in rows if r[0] != r[1]]
    print("logcat: %d count changes, %d where the label's count and the pool's live count differ"
          % (len(rows), len(mismatched)))
    return 0 if not mismatched else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
