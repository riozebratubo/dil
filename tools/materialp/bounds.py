"""Bounding box of the pixels of one colour (within a tolerance) in a shot.

    python tools/materialp/bounds.py SHOT #rrggbb [TOL] [X0 Y0 X1 Y1]
"""
import sys
sys.path.insert(0, __import__("os").path.dirname(__file__))
from probe import load

img = load(sys.argv[1])
want = tuple(int(sys.argv[2][i:i + 2], 16) for i in (1, 3, 5))
tol = int(sys.argv[3]) if len(sys.argv) > 3 else 0
box = [int(v) for v in sys.argv[4:8]] if len(sys.argv) > 7 else [0, 0, img.width - 1, img.height - 1]
px = img.load()
xs, ys = [], []
for y in range(box[1], box[3] + 1):
    for x in range(box[0], box[2] + 1):
        c = px[x, y]
        if all(abs(c[i] - want[i]) <= tol for i in range(3)):
            xs.append(x); ys.append(y)
if xs:
    print(f"x {min(xs)}..{max(xs)} ({max(xs)-min(xs)+1})  y {min(ys)}..{max(ys)} ({max(ys)-min(ys)+1})  n {len(xs)}")
else:
    print("none")
