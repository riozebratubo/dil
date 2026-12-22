# Turns the preview's BMP shots into the PNGs docs/dil_controls embeds.
#
#     python tools/docs-guides/dil-controls/bmp2png.py
#
# Reads tools/docs-guides/dil-controls/shots/<style>/<name>.bmp and writes
# docs/dil_controls/images/<name>-<style>.png. Each shot is cut below its
# content: the rows at the bottom that are all the page's own colour (the
# colour of the bottom-left pixel) go, leaving a 24 px margin, so a page whose
# controls take a third of the phone is a third of a phone tall. A shot with a
# popup or a drawer open is a whole screen and is kept whole (`-full` names,
# and anything whose bottom rows are not one plain colour).

import os
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
SHOTS = os.path.join(HERE, 'shots')
OUT = os.path.join(ROOT, 'docs', 'dil_controls', 'images')
KEEP_WHOLE = ('navigation', 'navigation-drawer', 'stack', 'stack-detail', 'containers',
              'popups-dialog', 'popups-popup', 'popups-message', 'popups-form', 'color-dialog')


def close(a, b, tol=6):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def bands(img):
    # The status bar band at the top and the navigation bar band at the foot,
    # which the preview shades: rows of the colour the very first (last) row
    # has, read in the middle of the screen.
    w, h = img.size
    px = img.load()
    top_c = px[w // 2, 1]
    top = 1
    while top < h // 3 and close(px[w // 2, top], top_c, 2) and close(px[w // 4, top], top_c, 2):
        top += 1
    bot_c = px[w // 2, h - 2]
    bottom = h - 2
    while bottom > h * 2 // 3 and close(px[w // 2, bottom], bot_c, 2) and close(px[w // 4, bottom], bot_c, 2):
        bottom -= 1
    return top, bottom + 1


def crop(img, trim):
    w, h = img.size
    top, bottom = bands(img)
    img = img.crop((1, top, w - 1, bottom))
    if not trim:
        return img
    w, h = img.size
    px = img.load()
    bg = px[w // 2, h - 3]
    last = h
    for y in range(h - 1, 0, -1):
        if not all(close(px[x, y], bg) for x in range(4, w - 4, 2)):
            last = y + 1
            break
    return img.crop((0, 0, w, min(h, last + 16)))


def main():
    os.makedirs(OUT, exist_ok=True)
    n = 0
    for style in sorted(os.listdir(SHOTS)):
        d = os.path.join(SHOTS, style)
        if not os.path.isdir(d):
            continue
        for f in sorted(os.listdir(d)):
            if not f.endswith('.bmp'):
                continue
            name = f[:-4]
            img = Image.open(os.path.join(d, f)).convert('RGB')
            img = crop(img, name not in KEEP_WHOLE)
            dst = os.path.join(OUT, '%s-%s.png' % (name, style))
            img.save(dst, optimize=True)
            n += 1
            print('%-40s %dx%d' % (os.path.relpath(dst, ROOT), img.size[0], img.size[1]))
    print(n, 'images')


if __name__ == '__main__':
    sys.exit(main())
