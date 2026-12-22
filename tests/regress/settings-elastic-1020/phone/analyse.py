"""Reads a dilflick logcat trace (swipes.sh) and reports, per swipe, what the
Flickable did: drag start delay, release velocity, peak overshoot past each
end, where it came to rest, and anything odd (cancel, lost grab, content
height changing, rest outside the bounds)."""
import re
import sys

path = sys.argv[1]
swipes = []
cur = None
for line in open(path, encoding="utf-8", errors="replace"):
    if "dilflick" not in line:
        continue
    msg = line.split("dilflick:", 1)[1].strip()
    if msg.startswith("SWIPE"):
        cur = {"name": msg, "lines": []}
        swipes.append(cur)
        continue
    if cur is None:
        cur = {"name": "(before first swipe)", "lines": []}
        swipes.append(cur)
    cur["lines"].append(msg)

num = r"(-?[\d.]+)"
for s in swipes:
    odd = []
    chs = set()
    lo, hi, mx = 1e9, -1e9, None
    last_y = None
    rel = None
    views = set()
    for m in [x for x in s["lines"] if len(x.split()) > 1]:
        kind = m.split()[0]
        views.add(m.split()[1])
        if kind in ("cancel", "move-lost"):
            odd.append(m)
        if kind == "release":
            rel = m
        if kind == "tick":
            g = re.search(r"y " + num + "->" + num + r" placed " + num + r" vel " + num + r" max " + num + r" ch " + num, m)
            if g:
                y = float(g.group(2))
                mx = float(g.group(5))
                chs.add(g.group(6))
                lo, hi = min(lo, y), max(hi, y)
                last_y = y
    print(s["name"], "views", len(views))
    if rel:
        print("   ", rel)
    if mx is not None:
        print("    min %.1f max-seen %.1f bound-max %.1f rest %.1f ch %s" % (lo, hi, mx, last_y, sorted(chs)))
        if last_y < -0.5 or last_y > mx + 0.5:
            odd.append("REST OUTSIDE BOUNDS %.1f" % last_y)
        if len(chs) > 1:
            odd.append("CONTENT HEIGHT CHANGED %s" % sorted(chs))
    for o in odd:
        print("    !!", o)
