"""Where two shots differ. Prints the bounding boxes of 16x16 cells
whose largest channel difference passes a threshold, merged per row band, and
writes a diff picture (the difference, amplified) beside the first.

    python tests/lang-gfx/diffmap.py build/gfx-g6.bmp build/gfx-g6-gl.bmp [threshold]
"""
import sys

from PIL import Image, ImageChops

a = Image.open(sys.argv[1]).convert('RGB')
b = Image.open(sys.argv[2]).convert('RGB')
thr = int(sys.argv[3]) if len(sys.argv) > 3 else 24
d = ImageChops.difference(a, b)
w, h = d.size
px = d.load()
cells = []
for cy in range(0, h, 16):
    for cx in range(0, w, 16):
        m = 0
        for y in range(cy, min(cy + 16, h)):
            for x in range(cx, min(cx + 16, w)):
                p = px[x, y]
                m = max(m, p[0], p[1], p[2])
        if m >= thr:
            cells.append((cx, cy, m))
for cx, cy, m in cells:
    print(f'cell ({cx},{cy}) max {m}')
print(len(cells), 'cells over', thr)
amp = d.point(lambda v: min(255, v * 8))
out = sys.argv[1].rsplit('.', 1)[0] + '-diff.png'
amp.save(out)
print('wrote', out)
