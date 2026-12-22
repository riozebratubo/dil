# Measures the Files path box (its border rows) and the ink rows of the text
# inside it, in a window-shot.ps1 capture. Usage: python measure.py shot.png [x0 x1]
import sys
from PIL import Image

img = Image.open(sys.argv[1]).convert("RGB")
x0 = int(sys.argv[2]) if len(sys.argv) > 2 else 186
x1 = int(sys.argv[3]) if len(sys.argv) > 3 else 260
W, H = img.size
col = 400  # a column inside the box, right of the text
# border: scan down column `col` between y 30..90, print luminance
def lum(p): return (p[0] * 299 + p[1] * 587 + p[2] * 114) // 1000
print("column", col)
for y in range(36, 90):
    print(y, lum(img.getpixel((col, y))))
bg = lum(img.getpixel((col, 62)))
rows = []
for y in range(36, 90):
    dark = min(lum(img.getpixel((x, y))) for x in range(x0, x1))
    if dark < bg - 60:
        rows.append(y)
print("ink rows", rows[:1], rows[-1:] if rows else None, "bg", bg)
