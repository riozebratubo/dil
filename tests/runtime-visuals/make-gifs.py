#!/usr/bin/env python3
"""Makes the GIFs dil-v7's gif-test decodes, and the reference each has to match.

Every GIF is written twice: the .gif itself, and one .rgba per frame holding
what Pillow's own decoder makes of that same file, already composed the way a
viewer would compose it. GIF is lossless, so DIL has to agree exactly.

    python tests/runtime-visuals/make-gifs.py <out-dir>
"""
import os
import struct
import sys

from PIL import Image, ImageDraw, ImageSequence


def reference(path, out_dir, name):
    """Every frame of `path`, composed, as raw RGBA."""
    im = Image.open(path)
    frames = 0
    delays = []
    for frame in ImageSequence.Iterator(im):
        rgba = frame.convert("RGBA")
        with open(os.path.join(out_dir, f"{name}.{frames}.rgba"), "wb") as f:
            f.write(rgba.tobytes())
        delays.append(frame.info.get("duration", 100))
        frames += 1
    with open(os.path.join(out_dir, f"{name}.txt"), "w", encoding="ascii") as f:
        f.write(f"{im.size[0]} {im.size[1]} {frames}\n")
        f.write(" ".join(str(d) for d in delays) + "\n")
    return frames


def still(out_dir):
    """One frame, a full palette, no transparency: the plain case."""
    im = Image.new("RGB", (96, 64))
    d = ImageDraw.Draw(im)
    for x in range(96):
        for y in range(64):
            im.putpixel((x, y), (x * 255 // 95, y * 255 // 63, (x + y) % 256))
    d.rectangle([10, 10, 40, 30], fill=(255, 0, 0))
    d.ellipse([50, 30, 90, 60], fill=(0, 0, 255))
    p = im.convert("P", palette=Image.ADAPTIVE, colors=256)
    path = os.path.join(out_dir, "still.gif")
    p.save(path)
    return reference(path, out_dir, "still")


def interlaced(out_dir):
    """The same picture written in GIF's four interlace passes."""
    im = Image.new("P", (80, 48))
    im.putpalette(sum(([i, 255 - i, (i * 3) % 256] for i in range(256)), []))
    for x in range(80):
        for y in range(48):
            im.putpixel((x, y), (x * 3 + y * 5) % 256)
    path = os.path.join(out_dir, "interlaced.gif")
    im.save(path, interlace=True)
    return reference(path, out_dir, "interlaced")


def animated(out_dir):
    """Four frames that each paint over part of the last, with a delay."""
    frames = []
    for i in range(4):
        im = Image.new("RGB", (64, 64), (20, 20, 30))
        d = ImageDraw.Draw(im)
        d.rectangle([0, 0, 63, 63], fill=(20, 20, 30))
        d.ellipse([8 + i * 10, 8, 28 + i * 10, 28], fill=(255, 200 - i * 40, 40))
        d.rectangle([4, 40, 60, 56], fill=(40, 90 + i * 40, 200))
        frames.append(im.convert("P", palette=Image.ADAPTIVE, colors=64))

    path = os.path.join(out_dir, "animated.gif")
    frames[0].save(path, save_all=True, append_images=frames[1:],
                   duration=[80, 120, 160, 200], loop=0, disposal=1)
    return reference(path, out_dir, "animated")


def transparent(out_dir):
    """Frames with a transparent index, so what is underneath has to stay."""
    frames = []
    for i in range(3):
        im = Image.new("P", (48, 48), 0)
        im.putpalette([0, 0, 0,  255, 0, 0,  0, 255, 0,  0, 0, 255] + [0] * (252 * 3))
        d = ImageDraw.Draw(im)
        d.rectangle([i * 8, i * 8, i * 8 + 15, i * 8 + 15], fill=i + 1)
        frames.append(im)

    path = os.path.join(out_dir, "transparent.gif")
    frames[0].save(path, save_all=True, append_images=frames[1:],
                   duration=100, loop=0, transparency=0, disposal=1)
    return reference(path, out_dir, "transparent")


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
    os.makedirs(out_dir, exist_ok=True)
    for fn in (still, interlaced, animated, transparent):
        name = fn.__name__
        n = fn(out_dir)
        print(f"{name}: {n} frame(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
