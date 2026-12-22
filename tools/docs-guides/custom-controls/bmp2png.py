"""BMP (the preview's --shot) to PNG, for the guide's images.

    python bmp2png.py <in.bmp> <out.png>
"""
import sys

from PIL import Image

Image.open(sys.argv[1]).convert("RGB").save(sys.argv[2], optimize=True)
