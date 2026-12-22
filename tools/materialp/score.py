"""Mean absolute difference of each gallery page from the recorded old look,
for one or more styles shot by tools/materialp/shoot.ps1.

    python tools/materialp/score.py materialp material2
"""
import pathlib
import sys

from PIL import Image, ImageChops

ROOT = pathlib.Path(__file__).resolve().parents[2]
BEFORE = ROOT / "tests/snapshots/images/material2-before"


def mean_diff(a, b):
    if a.size != b.size:
        return float("nan")
    h = ImageChops.difference(a, b).convert("L").histogram()
    return sum(i * c for i, c in enumerate(h)) / sum(h)


def main():
    styles = sys.argv[1:]
    names = sorted(p.stem for p in BEFORE.glob("*.bmp"))
    print(f"{'page':20s}" + "".join(f"{s:>12s}" for s in styles))
    totals = [0.0] * len(styles)
    for n in names:
        a = Image.open(BEFORE / f"{n}.bmp").convert("RGB")
        row = []
        for i, s in enumerate(styles):
            p = ROOT / "tools/materialp/shots" / s / f"{n}.bmp"
            v = mean_diff(a, Image.open(p).convert("RGB")) if p.exists() else float("nan")
            totals[i] += v
            row.append(v)
        print(f"{n:20s}" + "".join(f"{v:12.2f}" for v in row))
    print(f"{'mean':20s}" + "".join(f"{t / len(names):12.2f}" for t in totals))


if __name__ == "__main__":
    main()
