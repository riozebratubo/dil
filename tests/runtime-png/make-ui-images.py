# The demo's pictures, drawn rather than shipped as binaries.
#
#   python tests/runtime-png/make-ui-images.py ui/images
#
# Four of them, each chosen to exercise a different path through dilc:
#
#   logo.png      240x80  RGBA, a gradient -- pixels dwarf the PNG, so the
#                         binary carries the PNG and decodes it at startup
#   chevron.png    24x24  RGBA, a few strokes -- small enough that its pixels
#                         go in directly and nothing is decoded on the device
#   dot_on.png     16x16  and dot_off.png: the same shape in two colours, named
#                         by an expression at run time rather than by a literal
#
# Re-running it rewrites them byte for byte, so a rebuild does not churn.
import os
import struct
import sys
import zlib


def write_rgba(path, width, height, pixels):
    """`pixels` is a function (x, y) -> (r, g, b, a)."""
    raw = bytearray()
    for y in range(height):
        raw.append(0)          # no filter: these are small and it keeps them stable
        for x in range(width):
            raw += bytes(pixels(x, y))

    def chunk(tag, body):
        return (struct.pack('>I', len(body)) + tag + body +
                struct.pack('>I', zlib.crc32(tag + body) & 0xFFFFFFFF))

    out = b'\x89PNG\r\n\x1a\n'
    out += chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0))
    out += chunk(b'IDAT', zlib.compress(bytes(raw), 9))
    out += chunk(b'IEND', b'')

    with open(path, 'wb') as f:
        f.write(out)
    print('%-28s %5d bytes' % (path, len(out)))


def logo(out):
    w, h = 240, 80

    def px(x, y):
        # A violet-to-teal wash with a soft rounded edge, so the alpha channel
        # is doing something visible.
        t = x / (w - 1.0)
        r = int(122 + (24 - 122) * t)
        g = int(90 + (200 - 90) * t)
        b = int(240 + (190 - 240) * t)

        # Rounded corners: distance from the nearest corner centre.
        rad = 16.0
        cx = min(max(x, rad), w - 1 - rad)
        cy = min(max(y, rad), h - 1 - rad)
        d = ((x - cx) ** 2 + (y - cy) ** 2) ** 0.5
        a = 255 if d <= rad - 1 else (0 if d >= rad else int(255 * (rad - d)))

        # A band across the middle, so there is something to see at any size.
        if 34 <= y <= 46 and 20 <= x <= w - 21:
            r, g, b = 255, 255, 255
        return (r, g, b, a)

    write_rgba(os.path.join(out, 'logo.png'), w, h, px)


def chevron(out):
    n = 24

    def px(x, y):
        # A ">" two pixels thick, drawn as the set of points near its two arms.
        def near(ax, ay, bx, by):
            vx, vy = bx - ax, by - ay
            t = ((x - ax) * vx + (y - ay) * vy) / float(vx * vx + vy * vy)
            t = min(max(t, 0.0), 1.0)
            dx, dy = x - (ax + t * vx), y - (ay + t * vy)
            return (dx * dx + dy * dy) ** 0.5

        d = min(near(8, 5, 16, 12), near(16, 12, 8, 19))
        if d <= 1.4:
            return (232, 232, 240, 255)
        if d <= 2.4:
            return (232, 232, 240, int(255 * (2.4 - d) / 1.0))
        return (0, 0, 0, 0)

    write_rgba(os.path.join(out, 'chevron.png'), n, n, px)


def dot(out, name, colour):
    n = 16

    def px(x, y):
        d = ((x - 7.5) ** 2 + (y - 7.5) ** 2) ** 0.5
        if d <= 5.5:
            return colour + (255,)
        if d <= 6.5:
            return colour + (int(255 * (6.5 - d)),)
        return (0, 0, 0, 0)

    write_rgba(os.path.join(out, name), n, n, px)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else 'ui/images'
    os.makedirs(out, exist_ok=True)
    logo(out)
    chevron(out)
    dot(out, 'dot_on.png', (96, 220, 140))
    dot(out, 'dot_off.png', (90, 90, 104))


main()
