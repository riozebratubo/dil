"""Zoomed crops with the accessibility box drawn over the pixels: the 8 key
and the display 0, per variant. Red: the a11y box (offset-calibrated); green:
its vertical middle.

    python tests/regress/btn-align-1008/overlay.py material2 material
"""
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.path.join(HERE, '..', '..', '..', 'build', 'calctheme-shots')
K = 1.0433
ZOOM = 5


def sat(px):
    r, g, b = px[:3]
    return max(r, g, b) - min(r, g, b)


def boxes(path, role):
    out = []
    with open(path, encoding='utf-8') as f:
        for line in f:
            if line.startswith('#'):
                continue
            parts = line.rstrip('\n').split(' ')
            if len(parts) >= 7 and parts[1] == role:
                out.append((' '.join(parts[6:]),
                            float(parts[2]), float(parts[3]), float(parts[4]), float(parts[5])))
    return out


def offset(img, eq):
    data = img.load()
    sx1 = sy1 = -1
    for py in range(int(img.height * 0.4), img.height):
        for px in range(img.width):
            if sat(data[px, py]) > 60:
                sx1 = max(sx1, px)
                sy1 = max(sy1, py)
    return (sx1 + 1 - (eq[1] + eq[3]) * K, sy1 + 1 - (eq[2] + eq[4]) * K)


def tile(img, box, ox, oy, pad=6):
    name, x, y, w, h = box
    x0, y0 = x * K + ox, y * K + oy
    x1, y1 = (x + w) * K + ox, (y + h) * K + oy
    crop = img.crop((int(x0) - pad, int(y0) - pad, int(x1) + pad, int(y1) + pad))
    crop = crop.resize((crop.width * ZOOM, crop.height * ZOOM), Image.NEAREST)
    d = ImageDraw.Draw(crop)
    bx0, by0 = (x0 - int(x0) + pad) * ZOOM, (y0 - int(y0) + pad) * ZOOM
    bx1, by1 = bx0 + w * K * ZOOM, by0 + h * K * ZOOM
    d.rectangle((bx0, by0, bx1, by1), outline=(255, 0, 0), width=1)
    mid = (by0 + by1) / 2
    d.line((bx0, mid, bx1, mid), fill=(0, 200, 0), width=1)
    return crop


def main():
    variants = sys.argv[1:] or ['material2', 'material']
    rows = []
    for v in variants:
        png = os.path.join(SHOTS, f'align-{v}.png')
        txt = os.path.join(SHOTS, f'align-{v}.txt')
        img = Image.open(png).convert('RGB')
        bb = boxes(txt, 'Button')
        eq = [b for b in bb if b[0] == '='][0]
        ox, oy = offset(img, eq)
        eight = [b for b in bb if b[0] == '8'][0]
        tiles = [tile(img, eight, ox, oy)]
        st = [b for b in boxes(txt, 'StaticText') if b[0] == '0']
        if st:
            n, x, y, w, h = st[0]
            tiles.append(tile(img, (n, x + w - 60, y, 60, h), ox, oy))
        rows.append((v, tiles))

    w = max(sum(t.width + 10 for t in ts) for _, ts in rows) + 10
    h = sum(max(t.height for t in ts) + 30 for _, ts in rows) + 10
    out = Image.new('RGB', (w, h), (20, 20, 20))
    d = ImageDraw.Draw(out)
    y = 8
    for v, ts in rows:
        d.text((8, y), v, fill=(255, 255, 255))
        y += 18
        x = 8
        for t in ts:
            out.paste(t, (x, y))
            x += t.width + 10
        y += max(t.height for t in ts) + 12
    dest = os.path.join(SHOTS, 'btn-align-overlay.png')
    out.save(dest)
    print(dest)


if __name__ == '__main__':
    main()
