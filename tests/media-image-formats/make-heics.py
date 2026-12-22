#!/usr/bin/env python3
"""Makes the HEICs heic-test decodes, and the reference each is held to.

Run with the venv that has pillow-heif (libheif over x265 and libde265):

    build\\imgvenv\\Scripts\\python.exe tests/media-image-formats/make-heics.py <out-dir>

The reference is libheif's decode, transformations applied. The platform's
decoder (WIC on Windows) does the HEVC as libde265 does, to the bit; its
colour conversion is its own, so the test asks for a PSNR.

Each line of <out-dir>/list.txt: name width height min_psnr [opaque]

The bars are what WIC (Windows' HEIF and HEVC extensions) was measured to
reach once DIL has put its colour matrix right (see dil_heic_win32.cpp): its
own 4:2:0 chroma upsampling holds 8-bit pictures near 30-35 dB of libheif's
(4:4:4 reaches 40); a 10-bit picture it converts some way of its own (~23 dB);
a picture of odd size it crops a pixel off (~13 dB); alpha it does not read
(`opaque`: alpha has to come back 255, colour is not compared). A bar falling
short of these is a change in DIL or in Windows, either worth knowing.
"""
import math
import os
import sys

import numpy as np
import pillow_heif
from PIL import Image, ImageDraw

pillow_heif.register_heif_opener()


def photo(w, h, seed=0):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            r = int(127 + 127 * math.sin((x + seed) / 9.0) * math.cos(y / 13.0))
            g = (x * 255 // max(1, w - 1) + seed * 13) % 256
            b = (y * 255 // max(1, h - 1)) % 256
            px[x, y] = (r, g, b)
    d = ImageDraw.Draw(im)
    d.rectangle([w // 5, h // 4, w // 2, h // 2], fill=(250, 30, 30))
    d.ellipse([w // 2, h // 3, w - 3, h - 3], outline=(0, 0, 0), width=3)
    # Something only right side up is right side up: a corner marked.
    d.rectangle([0, 0, w // 6, h // 6], fill=(0, 0, 255))
    return im


def reference(path, out, name, min_psnr, lines, extra=""):
    im = Image.open(path).convert("RGBA")
    with open(os.path.join(out, name + ".rgba"), "wb") as f:
        f.write(im.tobytes())
    lines.append(f"{name} {im.size[0]} {im.size[1]} {min_psnr} {extra}".strip())


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    lines = []

    def save(name, im, min_psnr, extra="", **kw):
        path = os.path.join(out, name + ".heic")
        im.save(path, "HEIF", **kw)
        reference(path, out, name, min_psnr, lines, extra)

    save("h_420", photo(96, 64), 31, quality=85)
    save("h_444", photo(97, 61, 3), 38, quality=85, chroma=444)
    save("h_709_444", photo(96, 64), 60, quality=95, chroma=444, matrix_coefficients=1)
    save("h_odd", photo(33, 17, 2), 11, quality=90)
    save("h_big", photo(640, 480, 5), 33, quality=80)
    rgba = photo(70, 45, 4).convert("RGBA")
    rgba.putalpha(Image.linear_gradient("L").resize((70, 45)).rotate(90))
    save("h_alpha", rgba, 0, "opaque", quality=85)

    # Ten bits: a 16-bit picture, which libheif writes at 10.
    arr = np.asarray(photo(80, 50, 6), dtype=np.uint16) * 257
    heif = pillow_heif.from_bytes(mode="RGB;16", size=(80, 50), data=arr.tobytes())
    path = os.path.join(out, "h_10bit.heic")
    heif.save(path, quality=90)
    reference(path, out, "h_10bit", 21, lines)

    # Oriented: Exif's orientation, which libheif writes as irot/imir. The
    # size has to come out turned; the pixels, near enough.
    for o in (3, 6, 8, 2, 5):
        exif = Image.Exif()
        exif[0x0112] = o
        save(f"h_orient{o}", photo(90, 60, o), 26, quality=88, exif=exif.tobytes())

    with open(os.path.join(out, "list.txt"), "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")
    for l in lines:
        print("made", l)


if __name__ == "__main__":
    main()
