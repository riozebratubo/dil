"""Recorded old-style screenshots beside a style's current ones, for review by eye.

    python tools/materialp/side_by_side.py OUT.png STYLE NAME [NAME...]

BEFORE is tests/snapshots/images/material2-before (the Material look as it was
on 2026-12-19, before material2 was rewritten); AFTER is tools/materialp/shots/STYLE
(from tools/materialp/shoot.ps1). Each NAME is a row: old | new | difference
(amplified). Prints the mean absolute difference per shot.
"""
import pathlib
import sys

from PIL import Image, ImageChops, ImageDraw

ROOT = pathlib.Path(__file__).resolve().parents[2]
BEFORE = ROOT / "tests/snapshots/images/material2-before"


def main():
    out_path, style, names = sys.argv[1], sys.argv[2], sys.argv[3:]
    after_dir = ROOT / "tools/materialp/shots" / style
    scale = float(__import__("os").environ.get("SBS_SCALE", "0.5"))
    rows = []
    for name in names:
        a = Image.open(BEFORE / f"{name}.bmp").convert("RGB")
        b = Image.open(after_dir / f"{name}.bmp").convert("RGB")
        if b.size != a.size:
            b2 = Image.new("RGB", a.size, "magenta")
            b2.paste(b, (0, 0))
            b = b2
        d = ImageChops.difference(a, b)
        hist = d.convert("L").histogram()
        mean = sum(i * c for i, c in enumerate(hist)) / max(1, sum(hist))
        print(f"{name:20s} mean diff {mean:6.2f}")
        d = d.point(lambda v: min(255, v * 4))
        imgs = [i.resize((int(i.width * scale), int(i.height * scale))) for i in (a, b, d)]
        row = Image.new("RGB", (sum(i.width for i in imgs) + 16, imgs[0].height + 16), "red")
        x = 0
        for i in imgs:
            row.paste(i, (x, 16))
            x += i.width + 8
        ImageDraw.Draw(row).text((4, 2), f"{name}   (old | {style} | diff x4)", fill="white")
        rows.append(row)
    out = Image.new("RGB", (max(r.width for r in rows), sum(r.height for r in rows)), "black")
    y = 0
    for r in rows:
        out.paste(r, (0, y))
        y += r.height
    out.save(out_path)


if __name__ == "__main__":
    main()
