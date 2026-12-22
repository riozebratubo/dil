"""Compare two build\\uiperf\\<tag> shot folders: per image, the differing box,
the largest channel difference and how many pixels differ by more than 8.
Writes <new>\\diff-<name>.png (difference amplified x8) for anything that differs.
Also prints D3D11 vs GL within the new folder."""
import os
import sys

from PIL import Image, ImageChops

old, new = sys.argv[1], sys.argv[2]


def stats(a, b):
    if a.size != b.size:
        return None, 'size %s vs %s' % (a.size, b.size), 0
    d = ImageChops.difference(a, b)
    mx = max(e[1] for e in d.getextrema())
    g = d.convert('L').point(lambda v: 255 if v > 8 else 0)
    n = sum(1 for v in g.getdata() if v)
    return d, mx, n


names = sorted(f for f in os.listdir(new) if f.endswith('.bmp'))
print('%-48s %6s %8s  %s' % ('image', 'max', 'px>8', 'box'))
for f in names:
    po = os.path.join(old, f)
    if not os.path.exists(po):
        print('%-48s  (no baseline)' % f)
        continue
    a = Image.open(po).convert('RGB')
    b = Image.open(os.path.join(new, f)).convert('RGB')
    d, mx, n = stats(a, b)
    if d is None:
        print('%-48s %s' % (f, mx))
        continue
    box = d.getbbox()
    print('%-48s %6d %8d  %s' % (f, mx, n, box))
    if box:
        d.point(lambda v: min(255, v * 8)).save(os.path.join(new, 'diff-' + f[:-4] + '.png'))

print()
print('D3D11 vs GL in', new)
for f in names:
    if f.endswith('-gl.bmp'):
        continue
    g = f[:-4] + '-gl.bmp'
    if g not in names:
        continue
    a = Image.open(os.path.join(new, f)).convert('RGB')
    b = Image.open(os.path.join(new, g)).convert('RGB')
    d, mx, n = stats(a, b)
    if d is not None:
        print('%-48s %6d %8d' % (f, mx, n))
