#!/usr/bin/env python3
"""Writes samples/imageformats/images/: one picture per format DIL reads, and
the same little animation as GIF, WebP and AVIF.

    build\\imgvenv\\Scripts\\python.exe tests/media-image-formats/make-sample-images.py

(The venv has pillow-heif, for the .heic; tests/media-image-formats/heic-test.ps1
makes it.)
"""
import math
import os

import pillow_heif
from PIL import Image, ImageDraw, ImageFont

pillow_heif.register_heif_opener()

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "samples", "imageformats", "images")


def scene(w, h, label, hue):
    """A sunset over hills, with the format's name on it."""
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        t = y / (h - 1)
        for x in range(w):
            r = int(255 * (1 - t) + 40 * t)
            g = int((120 + 60 * math.sin(x / 37.0 + hue)) * (1 - t) + 20 * t)
            b = int(90 * (1 - t) + 140 * t)
            px[x, y] = (r, g, b)
    d = ImageDraw.Draw(im)
    d.ellipse([w * 0.55, h * 0.18, w * 0.8, h * 0.18 + w * 0.25], fill=(255, 230, 120))
    pts = [(0, h)] + [(x, h * 0.62 + 18 * math.sin(x / 41.0 + hue)) for x in range(0, w + 1, 8)] + [(w, h)]
    d.polygon(pts, fill=(30, 70, 50))
    try:
        font = ImageFont.truetype("arial.ttf", h // 7)
    except OSError:
        font = ImageFont.load_default()
    d.text((14, 10), label, fill=(255, 255, 255), font=font)
    return im


def badge(size):
    """A round badge on transparency: what alpha is for."""
    im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    for r in range(size // 2, 0, -1):
        a = int(255 * min(1.0, r / (size * 0.12)))
        c = (40 + r * 3 % 200, 120, 230 - r % 120, 255 if r < size * 0.42 else a)
        d.ellipse([size / 2 - r, size / 2 - r, size / 2 + r, size / 2 + r], fill=c)
    d.ellipse([size * 0.3, size * 0.3, size * 0.7, size * 0.7], fill=(255, 255, 255, 120))
    return im


def spinner_frames(size, n):
    frames = []
    for k in range(n):
        im = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)
        for i in range(12):
            a = 2 * math.pi * i / 12
            fade = ((i - k) % 12) / 11.0
            alpha = int(40 + 215 * (1 - fade))
            cx, cy = size / 2 + math.cos(a) * size * 0.34, size / 2 + math.sin(a) * size * 0.34
            r = size * 0.07
            d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=(230, 90, 40, alpha))
        frames.append(im)
    return frames


def main():
    os.makedirs(OUT, exist_ok=True)
    w, h = 360, 220
    scene(w, h, "WebP (lossy)", 0.0).save(os.path.join(OUT, "sunset.webp"), "WEBP", quality=80)
    badge(160).save(os.path.join(OUT, "badge.webp"), "WEBP", lossless=True)
    scene(w, h, "AVIF", 1.0).save(os.path.join(OUT, "sunset.avif"), "AVIF", quality=70)
    badge(160).save(os.path.join(OUT, "badge.avif"), "AVIF", quality=80)
    scene(w, h, "HEIC", 2.0).save(os.path.join(OUT, "sunset.heic"), "HEIF", quality=80)
    scene(w, h, "PNG", 3.0).save(os.path.join(OUT, "sunset.png"))

    frames = spinner_frames(96, 12)
    frames[0].save(os.path.join(OUT, "spinner.webp"), "WEBP", save_all=True, append_images=frames[1:],
                   duration=70, loop=0, lossless=True)
    frames[0].save(os.path.join(OUT, "spinner.avif"), "AVIF", save_all=True, append_images=frames[1:],
                   duration=70, quality=80)
    # GIF has no partial transparency: the frames, which differ only in their
    # alpha, are put on white first (or Pillow, seeing them identical, keeps one).
    gif = []
    for f in frames:
        flat = Image.new("RGB", f.size, (255, 255, 255))
        flat.paste(f, mask=f)
        gif.append(flat.convert("P", palette=Image.Palette.ADAPTIVE))
    gif[0].save(os.path.join(OUT, "spinner.gif"), save_all=True, append_images=gif[1:], duration=70, loop=0)
    for f in sorted(os.listdir(OUT)):
        print(f, os.path.getsize(os.path.join(OUT, f)))


if __name__ == "__main__":
    main()
