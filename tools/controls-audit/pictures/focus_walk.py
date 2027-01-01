#!/usr/bin/env python3
"""Reads the Tab walk audit_six.cpp photographs (w-focus-<mode>-NN.png: the
page before any Tab, then after each one) and says, for every stop, where the
screen changed against the picture with no focus -- the ring, or whatever
else the style shows -- and how much. A stop where nothing changed has no
visible focus; a stop whose box is the one before's did not move.

    python focus_walk.py [style ...]         the table
    python focus_walk.py --strip [style ...]  and a strip of crops a style,
                                              in <shots>/grids/focus-<style>-<mode>.png

Reads build/controls-audit-shots (or DIL_AUDIT_SHOTS).
"""
import glob
import os
import sys

from PIL import Image, ImageChops, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
SHOTS = os.environ.get('DIL_AUDIT_SHOTS') or os.path.normpath(
    os.path.join(HERE, '..', '..', '..', 'build', 'controls-audit-shots'))
STYLES = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']


def lum(c):
    def f(v):
        v /= 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * f(c[0]) + 0.7152 * f(c[1]) + 0.0722 * f(c[2])


def contrast(a, b):
    la, lb = lum(a), lum(b)
    if la < lb:
        la, lb = lb, la
    return (la + 0.05) / (lb + 0.05)


def walk(style, mode, strip):
    files = sorted(glob.glob(os.path.join(SHOTS, style, 'w-focus-%s-*.png' % mode)))
    if len(files) < 2:
        return
    base = Image.open(files[0]).convert('RGB')
    rows, crops, last = [], [], None
    for f in files[1:]:
        im = Image.open(f).convert('RGB')
        diff = ImageChops.difference(im, base).convert('L').point(lambda v: 255 if v > 10 else 0)
        box = diff.getbbox()
        n = os.path.basename(f)[-6:-4]
        if not box:
            rows.append((n, 0, None, 0.0))
            last = None
            continue
        count = diff.histogram()[255]
        # The strongest change inside the box: what the ring's ink is against
        # what was there.
        best = 1.0
        region = diff.crop(box).load()
        a, b = im.crop(box).load(), base.crop(box).load()
        w, h = box[2] - box[0], box[3] - box[1]
        step = max(1, (w * h) // 40000)
        i = 0
        for y in range(h):
            for x in range(w):
                i += 1
                if i % step == 0 and region[x, y]:
                    c = contrast(a[x, y], b[x, y])
                    if c > best:
                        best = c
        rows.append((n, count, box, best))
        if strip and box != last:
            pad = 8
            crop = im.crop((max(0, box[0] - pad), max(0, box[1] - pad), min(im.width, box[2] + pad),
                            min(im.height, box[3] + pad)))
            if crop.width > 330:
                crop = crop.resize((330, max(1, crop.height * 330 // crop.width)), Image.LANCZOS)
            if crop.height > 150:
                crop = crop.resize((max(1, crop.width * 150 // crop.height), 150), Image.LANCZOS)
            crops.append((n, crop))
        last = box
    print('== %s %s' % (style, mode))
    prev = None
    for n, count, box, best in rows:
        note = ''
        if not box:
            note = 'NOTHING CHANGED'
        elif box == prev:
            note = 'same place as the stop before'
        elif best < 3.0:
            note = 'faint (under 3:1)'
        print('  %s  %6d px  %-22s %5.2f:1  %s' % (n, count, box if box else '-', best, note))
        prev = box
    if strip and crops:
        cols = 6
        cw, ch = 340, 170
        sheet = Image.new('RGB', (cols * cw, ((len(crops) + cols - 1) // cols) * ch), (255, 0, 255))
        d = ImageDraw.Draw(sheet)
        for i, (n, crop) in enumerate(crops):
            x, y = (i % cols) * cw, (i // cols) * ch
            d.rectangle([x, y, x + cw - 2, y + ch - 2], fill=(90, 90, 90))
            sheet.paste(crop, (x + 4, y + 16))
            d.text((x + 3, y + 2), n, fill=(255, 255, 255))
        os.makedirs(os.path.join(SHOTS, 'grids'), exist_ok=True)
        sheet.save(os.path.join(SHOTS, 'grids', 'focus-%s-%s.png' % (style, mode)))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    strip = '--strip' in sys.argv
    for style in (args or STYLES):
        for mode in ('light', 'dark'):
            walk(style, mode, strip)


if __name__ == '__main__':
    main()
