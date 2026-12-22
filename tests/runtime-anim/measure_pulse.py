# Measures the demo's pulse in the --frame-time shots, and compares its width
# with the ease-in-out curve the runtime should have followed.
#
#   python tests/runtime-anim/measure_pulse.py
#
# The shots come from
#   tools\preview.ps1 --frame-time 16ms --set-delay 0.5 --set alarm=true --frames N --shot fN.bmp
# `alarm` turns on the `ringing` state, whose pulse.width goes from 40 to 120 dp
# over 600 ms, ease-in-out. The pulse is found by its final colour in f90.
from PIL import Image

DIR, SCALE = 'build/v25-shots/', 0.9603    # px per dp, as the preview printed
FRAMES = [33, 43, 52, 63, 90]

def dist(a, b):
    return sum(abs(x - y) for x, y in zip(a[:3], b[:3]))

def ease_in_out(u):
    x1, y1, x2, y2 = 0.42, 0.0, 0.58, 1.0
    bx = lambda t: 3*x1*t*(1-t)**2 + 3*x2*t*t*(1-t) + t**3
    by = lambda t: 3*y1*t*(1-t)**2 + 3*y2*t*t*(1-t) + t**3
    lo, hi = 0.0, 1.0
    for _ in range(80):
        mid = (lo + hi) / 2
        lo, hi = (mid, hi) if bx(mid) < u else (lo, mid)
    return by((lo + hi) / 2)

final = Image.open(DIR + 'f90.bmp').convert('RGB')
px = final.load()
hits = [(x, y) for y in range(final.size[1]) for x in range(final.size[0])
        if dist(px[x, y], (0xe0, 0x5a, 0x5a)) <= 24]
x0 = min(x for x, _ in hits); y0 = min(y for _, y in hits); y1 = max(y for _, y in hits)
yc = (y0 + y1) // 2
print('pulse found at x=%d, rows %d-%d, measuring row %d' % (x0, y0, y1, yc))

def width_px(name):
    im = Image.open(DIR + name + '.bmp').convert('RGB')
    p = im.load()
    bg = p[x0 - 4, yc]
    core = p[x0 + 3, yc]
    full = max(dist(core, bg), 1)
    # The run of pixels that are not background, with the two antialiased
    # ends counted by how much of the pulse's colour they carry.
    left = x0 + 3
    while left > 0 and dist(p[left - 1, yc], bg) > 6:
        left -= 1
    right = x0 + 3
    while right < im.size[0] - 1 and dist(p[right + 1, yc], bg) > 6:
        right += 1
    cover = sum(min(dist(p[x, yc], bg) / full, 1.0) for x in range(left, right + 1))
    return cover

print('\nframe  measured dp   ease-in-out dp (start frame 32 / 33 / 34)   linear dp (33)')
for n in FRAMES:
    dp = width_px('f%d' % n) / SCALE
    eased = [40 + 80 * ease_in_out(min(max(16.0 * (n - s) / 600.0, 0.0), 1.0)) for s in (32, 33, 34)]
    linear = 40 + 80 * min(max(16.0 * (n - 33) / 600.0, 0.0), 1.0)
    print('%5d  %8.1f      %6.1f / %6.1f / %6.1f                  %6.1f' % (n, dp, eased[0], eased[1], eased[2], linear))
