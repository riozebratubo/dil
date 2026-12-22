#!/usr/bin/env python3
"""The four pictures jpeg-dtest.ps1 makes with System.Drawing, made with Pillow for the Linux port
(jpeg-dtest.sh): each as <name>.jpg and, as the reference, that same JPEG decoded by libjpeg as raw RGBA
(<name>.rgba). Same sizes, contents and qualities as the PowerShell; the encoder and the reference decoder are
libjpeg's instead of GDI+'s.

    make-jpegs.py <out dir>
"""
import math
import os
import sys

from PIL import Image, ImageDraw

out = sys.argv[1]
os.makedirs(out, exist_ok=True)


def save_pair(img, name, quality):
    jpg = os.path.join(out, name + '.jpg')
    img.save(jpg, 'JPEG', quality=quality)
    back = Image.open(jpg).convert('RGBA')
    with open(os.path.join(out, name + '.rgba'), 'wb') as f:
        f.write(back.tobytes())


# A smooth gradient: the easy case, and the one where a wrong inverse transform shows up as banding.
b = Image.new('RGB', (160, 120))
b.putdata([(int(x * 255 / 159), int(y * 255 / 119), 128) for y in range(120) for x in range(160)])
save_pair(b, 'gradient', 92)

# Hard edges and saturated colour: where chroma subsampling and ringing show.
b = Image.new('RGB', (128, 128), (255, 255, 255))
g = ImageDraw.Draw(b)
g.rectangle((8, 8, 8 + 48 - 1, 8 + 48 - 1), fill=(255, 0, 0))
g.rectangle((64, 8, 64 + 48 - 1, 8 + 48 - 1), fill=(0, 0, 255))
g.ellipse((16, 70, 16 + 90, 70 + 44), fill=(0, 0, 0))
g.line((0, 0, 127, 127), fill=(0, 255, 0), width=3)
save_pair(b, 'sharp', 85)

# Wide and short, so the width is not a multiple of an MCU: the padding path.
b = Image.new('RGB', (240, 80))
px = []
for y in range(80):
    for x in range(240):
        v = int(128 + 127 * math.sin((x + y) * 0.08))
        px.append((v, 255 - v, int(x * 255 / 239)))
b.putdata(px)
save_pair(b, 'photo', 90)

# One component: a greyscale JPEG takes the non-interleaved path.
b = Image.new('L', (100, 100))
b.putdata([(x * 2 + y * 3) % 256 for y in range(100) for x in range(100)])
save_pair(b, 'grey', 95)

print('made the pictures in', out)
