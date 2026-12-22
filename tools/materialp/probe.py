"""Read pixels out of a recorded or new screenshot, to measure a style by eye.

    python tools/materialp/probe.py SHOT px X Y [X Y ...]      colours at points
    python tools/materialp/probe.py SHOT row Y X0 X1            runs of one colour along a row
    python tools/materialp/probe.py SHOT col X Y0 Y1            runs along a column
    python tools/materialp/probe.py SHOT crop X Y W H ZOOM OUT  a zoomed crop, saved as OUT

SHOT is a name in tests/snapshots/images/material2-before (old), or
STYLE/NAME for tools/materialp/shots/STYLE/NAME.bmp. Coordinates are the
shot's own pixels.
"""
import pathlib
import sys

from PIL import Image

ROOT = pathlib.Path(__file__).resolve().parents[2]


def load(shot):
    if "/" in shot:
        style, name = shot.split("/", 1)
        p = ROOT / "tools/materialp/shots" / style / f"{name}.bmp"
    else:
        p = ROOT / "tests/snapshots/images/material2-before" / f"{shot}.bmp"
        if not p.exists():
            p = p.with_suffix(".actual.png")
    return Image.open(p).convert("RGB")


def hexc(c):
    return "#%02x%02x%02x" % c


def runs(pixels):
    out = []
    start, cur = 0, pixels[0]
    for i, c in enumerate(pixels[1:], 1):
        if c != cur:
            out.append((start, i - 1, cur))
            start, cur = i, c
    out.append((start, len(pixels) - 1, cur))
    return out


def main():
    img = load(sys.argv[1])
    mode = sys.argv[2]
    a = [int(v) for v in sys.argv[3:] if v.lstrip("-").isdigit()]
    if mode == "size":
        print(img.size)
    elif mode == "px":
        for x, y in zip(a[0::2], a[1::2]):
            print(x, y, hexc(img.getpixel((x, y))))
    elif mode == "row":
        y, x0, x1 = a
        for s, e, c in runs([img.getpixel((x, y)) for x in range(x0, x1 + 1)]):
            print(f"x {s + x0:5d}..{e + x0:5d} ({e - s + 1:4d}) {hexc(c)}")
    elif mode == "col":
        x, y0, y1 = a
        for s, e, c in runs([img.getpixel((x, y)) for y in range(y0, y1 + 1)]):
            print(f"y {s + y0:5d}..{e + y0:5d} ({e - s + 1:4d}) {hexc(c)}")
    elif mode == "crop":
        x, y, w, h, z = a[:5]
        img.crop((x, y, x + w, y + h)).resize((w * z, h * z), Image.NEAREST).save(sys.argv[-1])
    else:
        raise SystemExit("mode: size, px, row, col or crop")


if __name__ == "__main__":
    main()
