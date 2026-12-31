"""Which audit pictures changed between two runs of shoot.ps1, and by how much.

    python before_after.py <before-dir> <after-dir> [style ...] [--pair name.png out.png]

Lists every picture that differs (share of pixels, bounding box). With --pair,
writes the before and the after of one picture side by side, a row per style.
"""
import os
import sys
from PIL import Image, ImageChops

args = sys.argv[1:]
pair = None
if "--pair" in args:
    i = args.index("--pair")
    pair = args[i + 1:i + 3]
    del args[i:i + 3]
before, after = args[:2]
styles = args[2:] or sorted(d for d in os.listdir(after) if os.path.isdir(os.path.join(after, d)))


def both(style, name):
    a, b = os.path.join(before, style, name), os.path.join(after, style, name)
    if not (os.path.exists(a) and os.path.exists(b)):
        return None
    return Image.open(a).convert("RGB"), Image.open(b).convert("RGB")


if pair:
    rows = [r for r in (both(s, pair[0]) for s in styles) if r]
    w = max(a.width + b.width for a, b in rows) + 12
    sheet = Image.new("RGB", (w, sum(max(a.height, b.height) + 8 for a, b in rows)), "#ff00ff")
    y = 0
    for a, b in rows:
        sheet.paste(a, (0, y))
        sheet.paste(b, (a.width + 12, y))
        y += max(a.height, b.height) + 8
    sheet.save(pair[1])
else:
    for s in styles:
        for name in sorted(os.listdir(os.path.join(after, s))):
            if not name.endswith(".png"):
                continue
            got = both(s, name)
            if not got:
                print(s, name, "NEW")
            elif got[0].size != got[1].size:
                print(s, name, "SIZE", got[0].size, got[1].size)
            else:
                d = ImageChops.difference(*got).convert("L").point(lambda v: 255 if v > 6 else 0)
                box = d.getbbox()
                if box:
                    n = d.histogram()[255]
                    print("%-12s %-44s %6.2f%%  %s" % (s, name, 100.0 * n / (d.width * d.height), box))
