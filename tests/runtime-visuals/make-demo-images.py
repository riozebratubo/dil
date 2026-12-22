#!/usr/bin/env python3
"""Makes the pictures the v7 demo page shows, into ui/images.

They are committed, small, and generated rather than drawn by hand so that the
demo carries no artwork of unclear provenance:

    photo.jpg   a JPEG, 4:2:0, big enough that sourceSize has something to do
    big.jpg     a much larger JPEG, enough work that decoding it on the frame
                thread would miss a frame -- what `asynchronous` is for
    spin.gif    an animated GIF, eight frames
    panel9.png  a nine-slice panel for BorderImage: rounded corners and a rule
                inset far enough that the corners keep their shape at any size

    python tests/runtime-visuals/make-demo-images.py [out-dir]
"""
import math
import os
import sys

from PIL import Image, ImageDraw


def photo(out_dir):
    w, h = 480, 320
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            # Something with edges and gradients both, so a decoder has work to
            # do and a crop has something recognisable in the middle.
            d = math.hypot(x - w * 0.5, y - h * 0.5)
            r = int(120 + 110 * math.sin(d * 0.05))
            g = int(110 + 120 * math.sin(x * 0.02 + 1.0))
            b = int(140 + 100 * math.cos(y * 0.03))
            px[x, y] = (max(0, min(255, r)), max(0, min(255, g)), max(0, min(255, b)))

    d = ImageDraw.Draw(im)
    d.ellipse([w * 0.34, h * 0.28, w * 0.66, h * 0.72], fill=(250, 245, 230))
    d.ellipse([w * 0.40, h * 0.36, w * 0.60, h * 0.64], fill=(30, 40, 70))
    d.rectangle([0, h - 28, w, h], fill=(20, 22, 30))
    d.rectangle([0, 0, w, 6], fill=(240, 90, 60))
    im.save(os.path.join(out_dir, "photo.jpg"), quality=88, subsampling=2)


def big(out_dir):
    # Large enough that decoding it costs tens of milliseconds -- the point is
    # that it happens on a worker and no frame is late. Smooth over most of its
    # area, with a band of detail, so it stays a sensible size on disk.
    w, h = 1600, 1200
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        fy = y / h
        for x in range(w):
            fx = x / w
            r = int(40 + 180 * fx)
            g = int(60 + 150 * fy)
            b = int(200 - 120 * fx * fy)
            if abs(fy - 0.5) < 0.12:
                # A textured band: detail for the decoder, and something whose
                # position is obvious in a screenshot.
                r = (r + x * 7 + y * 3) % 256
                g = (g + x * 3) % 256
            px[x, y] = (max(0, min(255, r)), max(0, min(255, g)), max(0, min(255, b)))

    d = ImageDraw.Draw(im)
    d.ellipse([w * 0.30, h * 0.22, w * 0.70, h * 0.78], fill=(250, 245, 230))
    d.ellipse([w * 0.42, h * 0.38, w * 0.58, h * 0.62], fill=(30, 40, 70))
    im.save(os.path.join(out_dir, "big.jpg"), quality=80, subsampling=2)


def spin(out_dir):
    size, n = 64, 8
    frames = []
    for i in range(n):
        im = Image.new("RGB", (size, size), (24, 24, 32))
        d = ImageDraw.Draw(im)
        for k in range(8):
            a = (i / n + k / 8.0) * 2 * math.pi
            x = size / 2 + math.cos(a) * 20
            y = size / 2 + math.sin(a) * 20
            v = int(60 + 195 * (1.0 - k / 8.0))
            d.ellipse([x - 5, y - 5, x + 5, y + 5], fill=(v, int(v * 0.55), 255 - v // 2))
        frames.append(im.convert("P", palette=Image.ADAPTIVE, colors=64))

    frames[0].save(os.path.join(out_dir, "spin.gif"), save_all=True,
                   append_images=frames[1:], duration=90, loop=0, disposal=1)


def panel9(out_dir):
    # 48 x 48 with 16-pixel corners: the middle is one colour, so stretching it
    # shows nothing, and the corners keep their radius however large it is drawn.
    n = 48
    im = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, n - 1, n - 1], radius=14, fill=(46, 46, 62, 255),
                        outline=(140, 120, 255, 255), width=3)
    # A highlight inside the top edge, which a nine-slice keeps at the top
    # however tall the panel is drawn.
    d.rounded_rectangle([4, 4, n - 5, n - 5], radius=10, outline=(84, 80, 120, 255), width=1)
    im.save(os.path.join(out_dir, "panel9.png"))


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join("ui", "images")
    os.makedirs(out_dir, exist_ok=True)
    photo(out_dir)
    big(out_dir)
    spin(out_dir)
    panel9(out_dir)
    for name in ("photo.jpg", "big.jpg", "spin.gif", "panel9.png"):
        p = os.path.join(out_dir, name)
        print(f"{name}: {os.path.getsize(p):,} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
