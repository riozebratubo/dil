"""fixes-1019 item 11: compare two folders of PNGs pixel by pixel and say
which differ, by how many pixels, and where (bounding box). Used for the
controls gallery (no accent set: must be identical) and customstyleguide.

    python compare.py <before-dir> <after-dir> [diff-out-dir]
"""
import os
import sys

from PIL import Image, ImageChops

before, after = sys.argv[1], sys.argv[2]
out = sys.argv[3] if len(sys.argv) > 3 else None
same = differ = 0
for name in sorted(os.listdir(before)):
    if not name.endswith(".png"):
        continue
    b = os.path.join(before, name)
    a = os.path.join(after, name)
    if not os.path.exists(a):
        print(f"{name}: missing after")
        continue
    ib = Image.open(b).convert("RGB")
    ia = Image.open(a).convert("RGB")
    if ib.size != ia.size:
        print(f"{name}: size {ib.size} -> {ia.size}")
        differ += 1
        continue
    d = ImageChops.difference(ib, ia)
    box = d.getbbox()
    if not box:
        same += 1
        continue
    n = sum(1 for p in d.getdata() if p != (0, 0, 0))
    print(f"{name}: {n} px differ, box {box}")
    differ += 1
    if out:
        os.makedirs(out, exist_ok=True)
        w, h = ib.size
        sheet = Image.new("RGB", (w * 2 + 8, h), (255, 255, 255))
        sheet.paste(ib, (0, 0))
        sheet.paste(ia, (w + 8, 0))
        sheet.save(os.path.join(out, name))
print(f"{same} identical, {differ} differ")
