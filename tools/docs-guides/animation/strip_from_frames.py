"""Lays the PPM frames frames/capture_frames.cpp wrote into one labelled
strip, docs/images/animation/swipe_away.png.

    .\\tools\\dil-test.ps1 -Suites tools\\docs-guides\\animation\\frames
    python tools/docs-guides/animation/strip_from_frames.py
"""

import glob
import os

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
SRC = os.path.join(HERE, "frames", "out")
OUT = os.path.join(ROOT, "docs", "images", "animation", "swipe_away.png")

LABELS = {
    "0_rest": "at rest",
    "1_drag": "dragged 67 dp",
    "2_drag": "dragged 167 dp",
    "3_letgo": "let go: flies off",
    "4_next": "next card comes up",
    "5_settled": "settled",
}

files = sorted(glob.glob(os.path.join(SRC, "*.ppm")))
tiles = [Image.open(f).convert("RGB") for f in files]
scale = 0.5
tiles = [t.resize((int(t.width * scale), int(t.height * scale)), Image.LANCZOS) for t in tiles]
gap, head = 8, 26
sheet = Image.new("RGB", (sum(t.width for t in tiles) + gap * (len(tiles) - 1), tiles[0].height + head), "white")
draw = ImageDraw.Draw(sheet)
try:
    font = ImageFont.truetype("segoeui.ttf", 15)
except OSError:
    font = ImageFont.load_default()
x = 0
for f, t in zip(files, tiles):
    sheet.paste(t, (x, head))
    name = os.path.splitext(os.path.basename(f))[0]
    draw.text((x + 4, 4), LABELS.get(name, name), fill=(60, 60, 70), font=font)
    x += t.width + gap
sheet.save(OUT)
print("wrote", OUT)
