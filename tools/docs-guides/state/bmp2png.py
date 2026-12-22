"""Converts the preview's BMP screenshots to PNG.

    python tools/docs-guides/state/bmp2png.py <in.bmp> [<out.png>]
"""
import pathlib
import sys

from PIL import Image

src = pathlib.Path(sys.argv[1])
dst = pathlib.Path(sys.argv[2]) if len(sys.argv) > 2 else src.with_suffix(".png")
Image.open(src).convert("RGB").save(dst, optimize=True)
print(dst)
