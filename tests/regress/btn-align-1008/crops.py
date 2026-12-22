"""Zoomed crops of single keypad buttons out of the calctheme shots, with a
horizontal line across the button's vertical middle, so the eye can judge
the glyph against the true centre.

    python tests/regress/btn-align-1008/crops.py material2 material ...
"""
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(HERE, '..', '..', '..', 'build', 'calctheme-shots')

COLS = [60, 170, 280, 388]
ROWS = [456, 566, 674, 784, 894]
KEYS = [('AC', 0, 0), ('7', 1, 0), ('8', 1, 1), ('plus', 3, 3), ('0', 4, 1)]
HALF_W, HALF_H = 54, 50
ZOOM = 4


def main():
    variants = sys.argv[1:] or ['material2', 'material']
    tiles = []
    for v in variants:
        path = os.path.join(SHOTS, f'{v}-portrait.png')
        img = Image.open(path).convert('RGB')
        row = []
        for name, r, c in KEYS:
            cx, cy = COLS[c], ROWS[r]
            crop = img.crop((cx - HALF_W, cy - HALF_H, cx + HALF_W, cy + HALF_H))
            crop = crop.resize((crop.width * ZOOM, crop.height * ZOOM), Image.NEAREST)
            d = ImageDraw.Draw(crop)
            # The cell's centre line (the key centres are the taps' targets).
            d.line((0, crop.height // 2, crop.width, crop.height // 2), fill=(255, 0, 0), width=1)
            row.append(crop)
        tiles.append((v, row))

    w = sum(t.width + 8 for t in tiles[0][1]) + 8
    h = sum(max(t.height for t in row) + 28 for _, row in tiles) + 8
    out = Image.new('RGB', (w, h), (30, 30, 30))
    d = ImageDraw.Draw(out)
    y = 8
    for v, row in tiles:
        d.text((8, y), v, fill=(255, 255, 255))
        y += 20
        x = 8
        for t in row:
            out.paste(t, (x, y))
            x += t.width + 8
        y += max(t.height for t in row) + 8
    dest = os.path.join(SHOTS, 'btn-align-crops.png')
    out.save(dest)
    print(dest)


if __name__ == '__main__':
    main()
