# Converts a dil-preview --shot BMP to PNG, optionally scaled down, for docs/.
#   python tools/docs-guides/testing/bmp_to_png.py shot.bmp docs/images/testing/x.png [max_width]
import sys

from PIL import Image

src, dst = sys.argv[1], sys.argv[2]
img = Image.open(src).convert("RGB")
if len(sys.argv) > 3:
    w = int(sys.argv[3])
    if img.width > w:
        img = img.resize((w, round(img.height * w / img.width)), Image.LANCZOS)
img.save(dst, optimize=True)
print(f"{dst}: {img.width}x{img.height}")
