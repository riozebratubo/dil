#!/usr/bin/env python3
"""Several pictures of ONE style in a grid, to look through a group of pages
at once (sheets.py puts one page of every style side by side instead).

    python grid.py <style> <mode> <out.png> <cols> <scale> <name> [<name> ...]

    python grid.py material light short.png 3 0.6 s-short-1 s-short-2 s-short-3

Reads build/controls-audit-shots (or DIL_AUDIT_SHOTS).
"""
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.environ.get('DIL_AUDIT_SHOTS') or os.path.normpath(
    os.path.join(HERE, '..', '..', '..', 'build', 'controls-audit-shots'))


def main():
    style, mode, out, cols, scale = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), float(sys.argv[5])
    ims = []
    for name in sys.argv[6:]:
        im = Image.open(os.path.join(SHOTS, style, '%s-%s.png' % (name, mode))).convert('RGB')
        im = im.resize((max(1, int(im.width * scale)), max(1, int(im.height * scale))), Image.LANCZOS)
        ims.append((name, im))
    w = max(im.width for _, im in ims)
    h = max(im.height for _, im in ims) + 14
    rows = (len(ims) + cols - 1) // cols
    sheet = Image.new('RGB', (cols * (w + 4), rows * (h + 4)), (255, 0, 255))
    d = ImageDraw.Draw(sheet)
    for i, (name, im) in enumerate(ims):
        x, y = (i % cols) * (w + 4), (i // cols) * (h + 4)
        d.rectangle([x, y, x + w, y + 13], fill=(0, 0, 0))
        d.text((x + 2, y + 1), '%s %s %s' % (style, name, mode), fill=(255, 255, 255))
        sheet.paste(im, (x, y + 14))
    sheet.save(out)


if __name__ == '__main__':
    main()
