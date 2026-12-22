# Writes the PNGs that png-test.cpp decodes, plus the pixels each one must
# decode to.
#
#   python tests/runtime-png/make-pngs.py <out-dir>
#
# Python's zlib is the reference encoder here: if dil_png.cpp reads back what
# zlib wrote, its inflate agrees with the one every PNG writer in the world uses.
# The cases cover the five colour types DIL reads, all five filter types, both
# fixed and dynamic Huffman blocks, a stored block, and a back-reference long
# enough to overlap itself.
#
# Each case writes two files: <name>.png and <name>.rgba, the latter being
# width, height and then four bytes per pixel, which is exactly what
# dil::decode_png must produce.
import os
import struct
import sys
import zlib


def chunk(tag, body):
    return (struct.pack('>I', len(body)) + tag + body +
            struct.pack('>I', zlib.crc32(tag + body) & 0xFFFFFFFF))


def write_png(path, width, height, colour, rows, palette=None, trns=None,
              level=6, strategy=zlib.Z_DEFAULT_STRATEGY, filters=None):
    """`rows` is one bytes object per scanline, already in the colour type's
    own layout. `filters` picks the filter byte per row; None means 0."""
    raw = bytearray()
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colour]
    prev = bytes(len(rows[0]))
    for y, row in enumerate(rows):
        f = 0 if filters is None else filters[y % len(filters)]
        raw.append(f)
        raw += apply_filter(f, row, prev, channels)
        prev = row

    c = zlib.compressobj(level, zlib.DEFLATED, 15, 9, strategy)
    data = c.compress(bytes(raw)) + c.flush()

    out = b'\x89PNG\r\n\x1a\n'
    out += chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, colour, 0, 0, 0))
    if palette is not None:
        out += chunk(b'PLTE', palette)
    if trns is not None:
        out += chunk(b'tRNS', trns)
    out += chunk(b'IDAT', data)
    out += chunk(b'IEND', b'')

    with open(path, 'wb') as f:
        f.write(out)


def apply_filter(f, row, prev, bpp):
    out = bytearray(len(row))
    for x in range(len(row)):
        a = row[x - bpp] if x >= bpp else 0
        b = prev[x]
        c = prev[x - bpp] if x >= bpp else 0
        if f == 0:
            v = row[x]
        elif f == 1:
            v = row[x] - a
        elif f == 2:
            v = row[x] - b
        elif f == 3:
            v = row[x] - (a + b) // 2
        else:
            v = row[x] - paeth(a, b, c)
        out[x] = v & 0xFF
    return bytes(out)


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def write_expected(path, width, height, pixels):
    """pixels: a flat list of (r, g, b, a)."""
    with open(path, 'wb') as f:
        f.write(struct.pack('>II', width, height))
        for p in pixels:
            f.write(bytes(p))


# ---------------------------------------------------------------------------

def case_rgba(out):
    """Every filter type in one image, and alpha that is not all 255."""
    w, h = 16, 5
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            p = (x * 16 % 256, (y * 50 + x * 3) % 256, (x * x) % 256, (255 - x * 8) % 256)
            row += bytes(p)
            pixels.append(p)
        rows.append(bytes(row))
    write_png(os.path.join(out, 'rgba.png'), w, h, 6, rows, filters=[0, 1, 2, 3, 4])
    write_expected(os.path.join(out, 'rgba.rgba'), w, h, pixels)


def case_rgb(out):
    w, h = 7, 4
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            p = (x * 30 % 256, y * 60 % 256, (x + y) * 20 % 256)
            row += bytes(p)
            pixels.append(p + (255,))
        rows.append(bytes(row))
    write_png(os.path.join(out, 'rgb.png'), w, h, 2, rows, filters=[4])
    write_expected(os.path.join(out, 'rgb.rgba'), w, h, pixels)


def case_grey(out):
    w, h = 9, 3
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            v = (x * 28 + y * 7) % 256
            row.append(v)
            pixels.append((v, v, v, 255))
        rows.append(bytes(row))
    write_png(os.path.join(out, 'grey.png'), w, h, 0, rows, filters=[1])
    write_expected(os.path.join(out, 'grey.rgba'), w, h, pixels)


def case_grey_alpha(out):
    w, h = 5, 5
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            v, a = (x * 50) % 256, (y * 60) % 256
            row += bytes((v, a))
            pixels.append((v, v, v, a))
        rows.append(bytes(row))
    write_png(os.path.join(out, 'grey_alpha.png'), w, h, 4, rows, filters=[2])
    write_expected(os.path.join(out, 'grey_alpha.rgba'), w, h, pixels)


def case_palette(out):
    """An indexed image with a short tRNS, so entries past its end are opaque."""
    colours = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 0), (10, 20, 30)]
    alpha = [0, 128]          # only the first two entries get one
    w, h = 8, 4
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            i = (x + y) % len(colours)
            row.append(i)
            a = alpha[i] if i < len(alpha) else 255
            pixels.append(colours[i] + (a,))
        rows.append(bytes(row))

    palette = b''.join(bytes(c) for c in colours)
    write_png(os.path.join(out, 'palette.png'), w, h, 3, rows,
              palette=palette, trns=bytes(alpha), filters=[0])
    write_expected(os.path.join(out, 'palette.rgba'), w, h, pixels)


def case_stored(out):
    """level 0: zlib emits stored blocks, so the no-compression path runs."""
    w, h = 6, 6
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            p = ((x * 41) % 256, (y * 37) % 256, 77, 255)
            row += bytes(p)
            pixels.append(p)
        rows.append(bytes(row))
    write_png(os.path.join(out, 'stored.png'), w, h, 6, rows, level=0)
    write_expected(os.path.join(out, 'stored.rgba'), w, h, pixels)


def case_fixed(out):
    """A tiny image compresses to a single fixed-Huffman block."""
    w, h = 2, 2
    pixels = [(1, 2, 3, 4), (5, 6, 7, 8), (9, 10, 11, 12), (13, 14, 15, 16)]
    rows = [bytes(pixels[0]) + bytes(pixels[1]), bytes(pixels[2]) + bytes(pixels[3])]
    write_png(os.path.join(out, 'fixed.png'), w, h, 6, rows,
              strategy=zlib.Z_FIXED)
    write_expected(os.path.join(out, 'fixed.rgba'), w, h, pixels)


def case_runs(out):
    """Long runs of one colour: back-references whose distance is smaller than
    their length, which only decode correctly a byte at a time."""
    w, h = 64, 20
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            p = (0x30, 0x60, 0x90, 255) if (y // 5) % 2 == 0 else (0xFF, 0xFF, 0xFF, 0)
            row += bytes(p)
            pixels.append(p)
        rows.append(bytes(row))
    write_png(os.path.join(out, 'runs.png'), w, h, 6, rows, level=9)
    write_expected(os.path.join(out, 'runs.rgba'), w, h, pixels)


def case_big(out):
    """Big enough to need several deflate blocks and a dynamic tree that is
    actually worth building."""
    w, h = 200, 120
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            p = ((x * y) % 256, (x ^ y) % 256, (x + 3 * y) % 256, 255 - (x % 64))
            row += bytes(p)
            pixels.append(p)
        rows.append(bytes(row))
    write_png(os.path.join(out, 'big.png'), w, h, 6, rows,
              filters=[0, 1, 2, 3, 4], level=9)
    write_expected(os.path.join(out, 'big.rgba'), w, h, pixels)


def case_one_pixel(out):
    write_png(os.path.join(out, 'one.png'), 1, 1, 6, [bytes((9, 8, 7, 6))])
    write_expected(os.path.join(out, 'one.rgba'), 1, 1, [(9, 8, 7, 6)])


def case_colour_key(out):
    """tRNS on grey and RGB pictures: one colour, as 16-bit samples, that is
    transparent wherever it appears."""
    w, h = 4, 2
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            v = 40 if (x + y) % 2 else 200
            row.append(v)
            pixels.append((v, v, v, 0 if v == 40 else 255))
        rows.append(bytes(row))
    write_png(os.path.join(out, 'grey_key.png'), w, h, 0, rows, trns=struct.pack('>H', 40))
    write_expected(os.path.join(out, 'grey_key.rgba'), w, h, pixels)

    key = (10, 20, 30)
    rows, pixels = [], []
    for y in range(h):
        row = bytearray()
        for x in range(w):
            p = key if (x + y) % 2 else (10, 20, 31)
            row += bytes(p)
            pixels.append(p + ((0,) if p == key else (255,)))
        rows.append(bytes(row))
    write_png(os.path.join(out, 'rgb_key.png'), w, h, 2, rows, trns=struct.pack('>HHH', *key))
    write_expected(os.path.join(out, 'rgb_key.rgba'), w, h, pixels)


# ---------------------------------------------------------------------------
# Every depth PNG allows, and Adam7 (review 2026-11-02i: they were refused).
# Written by a writer of their own, since write_png() is 8-bit only. Expected
# pixels follow dil_png.cpp's stated rules: a short sample scaled up to 8 bits
# (v * 255 / max), a 16-bit one rounded, (v * 255 + 32767) // 65535, and a
# tRNS key compared with the raw sample.

ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]


def pack_samples(samples, depth):
    if depth == 8:
        return bytes(samples)
    if depth == 16:
        return b''.join(struct.pack('>H', v) for v in samples)
    out, acc, n = bytearray(), 0, 0
    for v in samples:
        acc, n = (acc << depth) | v, n + depth
        if n == 8:
            out.append(acc)
            acc = n = 0
    if n:
        out.append(acc << (8 - n))
    return bytes(out)


def write_png_any(path, width, height, colour, depth, pixels, interlace=False, palette=None, trns=None):
    """pixels: one tuple of samples per pixel, at `depth`. Each row of each
    pass takes the filters in turn, so all five meet every depth."""
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colour]
    bpp = max(1, channels * depth // 8)
    raw = bytearray()
    f = 0
    for (x0, y0, dx, dy) in (ADAM7 if interlace else [(0, 0, 1, 1)]):
        xs, ys = list(range(x0, width, dx)), list(range(y0, height, dy))
        if not xs or not ys:
            continue
        prev = None
        for y in ys:
            row = pack_samples([v for x in xs for v in pixels[y * width + x]], depth)
            raw.append(f)
            raw += apply_filter(f, row, prev if prev is not None else bytes(len(row)), bpp)
            prev = row
            f = (f + 1) % 5
    out = b'\x89PNG\r\n\x1a\n'
    out += chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, depth, colour, 0, 0, 1 if interlace else 0))
    if palette is not None:
        out += chunk(b'PLTE', palette)
    if trns is not None:
        out += chunk(b'tRNS', trns)
    out += chunk(b'IDAT', zlib.compress(bytes(raw), 9))
    out += chunk(b'IEND', b'')
    with open(path, 'wb') as fh:
        fh.write(out)


def to8(v, depth):
    if depth == 8:
        return v
    if depth == 16:
        return (v * 255 + 32767) // 65535
    return v * 255 // ((1 << depth) - 1)


def expected_any(colour, depth, pixels, palette=None, trns=None):
    out = []
    for p in pixels:
        if colour == 0:
            g = to8(p[0], depth)
            key = struct.unpack('>H', trns)[0] if trns else -1
            out.append((g, g, g, 0 if p[0] == key else 255))
        elif colour == 2:
            key = struct.unpack('>HHH', trns) if trns else None
            out.append(tuple(to8(v, depth) for v in p) + (0 if key == tuple(p) else 255,))
        elif colour == 3:
            i = p[0]
            out.append(tuple(palette[3 * i:3 * i + 3]) + ((trns[i] if trns and i < len(trns) else 255),))
        elif colour == 4:
            g = to8(p[0], depth)
            out.append((g, g, g, to8(p[1], depth)))
        else:
            out.append(tuple(to8(v, depth) for v in p))
    return out


def case_depths(out):
    """Grey at 1, 2, 4 and 16 bits (one with a key), palettes at 1, 2 and 4
    (one with alpha), and RGB, grey+alpha and RGBA at 16 (RGB keyed); then the
    same kinds Adam7-interlaced, at sizes that leave some passes empty."""
    cases = []
    w, h = 13, 7   # widths that do not fill the last byte of a short row
    for depth in (1, 2, 4, 16):
        m = (1 << depth) - 1
        px = [((x * 3 + y * 5) % (m + 1),) for y in range(h) for x in range(w)]
        cases.append(('grey%d' % depth, 0, depth, px, None, None))
    m = 3
    px = [((x + y) % 4,) for y in range(h) for x in range(w)]
    cases.append(('grey2_key', 0, 2, px, None, struct.pack('>H', 3)))
    pal = bytes([255, 0, 0, 0, 255, 0, 0, 0, 255, 200, 200, 200] * 4)
    for depth in (1, 2, 4):
        n = 1 << depth
        px = [(((x * 7 + y) % n),) for y in range(h) for x in range(w)]
        cases.append(('palette%d' % depth, 3, depth, px, pal[:3 * n], None))
    px = [(((x + 2 * y) % 4),) for y in range(h) for x in range(w)]
    cases.append(('palette2_alpha', 3, 2, px, pal[:12], bytes([0, 128])))
    px = [((x * 5000) % 65536, (y * 9000) % 65536, 65535 - x * 1000) for y in range(h) for x in range(w)]
    key = px[3]
    cases.append(('rgb16_key', 2, 16, px, None, struct.pack('>HHH', *key)))
    px = [((x * 4000 + 127) % 65536, (y * 9001) % 65536) for y in range(h) for x in range(w)]
    cases.append(('grey_alpha16', 4, 16, px, None, None))
    px = [((x * 4999) % 65536, (y * 7001) % 65536, 32767 + x, 65535 - y * 128) for y in range(h) for x in range(w)]
    cases.append(('rgba16', 6, 16, px, None, None))
    for name, colour, depth, px, palette, trns in cases:
        write_png_any(os.path.join(out, name + '.png'), w, h, colour, depth, px, palette=palette, trns=trns)
        write_expected(os.path.join(out, name + '.rgba'), w, h, expected_any(colour, depth, px, palette, trns))

    # Adam7: 1x1 and 3x2 leave passes with no pixels; 17x11 has them all.
    for name, (iw, ih), colour, depth in (('adam7_rgba', (17, 11), 6, 8), ('adam7_palette4', (17, 11), 3, 4),
                                          ('adam7_grey16', (9, 10), 0, 16), ('adam7_one', (1, 1), 2, 8),
                                          ('adam7_small', (3, 2), 4, 8)):
        ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colour]
        m = (1 << depth) - 1
        px = [tuple(((x * 37 + y * 11 + c * 50) % (m + 1)) for c in range(ch)) for y in range(ih) for x in range(iw)]
        palette = bytes((i * 17) % 256 for i in range(3 * 16)) if colour == 3 else None
        write_png_any(os.path.join(out, name + '.png'), iw, ih, colour, depth, px, interlace=True, palette=palette)
        write_expected(os.path.join(out, name + '.rgba'), iw, ih, expected_any(colour, depth, px, palette))


# Files that must be refused, with a word the message has to contain.
def case_bad(out):
    with open(os.path.join(out, 'bad_signature.png'), 'wb') as f:
        f.write(b'GIF89a' + b'\0' * 60)

    # RGB at 4 bits: a depth PNG does not allow that colour type (16-bit and
    # interlaced pictures are read since 2026-11-02i).
    body = struct.pack('>IIBBBBB', 4, 4, 4, 2, 0, 0, 0)
    with open(os.path.join(out, 'bad_depth.png'), 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', body) +
                chunk(b'IDAT', zlib.compress(b'\0' * 100)) + chunk(b'IEND', b''))

    # Interlace method 2, which PNG does not have.
    body = struct.pack('>IIBBBBB', 4, 4, 8, 6, 0, 0, 2)
    with open(os.path.join(out, 'bad_interlace.png'), 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', body) +
                chunk(b'IDAT', zlib.compress(b'\0' * 100)) + chunk(b'IEND', b''))

    # Valid header, image data that is not a deflate stream.
    body = struct.pack('>IIBBBBB', 4, 4, 8, 6, 0, 0, 0)
    with open(os.path.join(out, 'bad_data.png'), 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', body) +
                chunk(b'IDAT', b'\x78\x9c' + b'\x99' * 40) + chunk(b'IEND', b''))

    # Header only: no IDAT at all.
    with open(os.path.join(out, 'bad_empty.png'), 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', body) + chunk(b'IEND', b''))

    # A chunk whose length, added to where it starts, wraps a 32-bit size_t
    # round to a small number: must be refused as running past the end, not
    # read. (On a 64-bit build there is nothing to wrap, and the same answer.)
    with open(os.path.join(out, 'bad_length.png'), 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', body) +
                struct.pack('>I', 0xFFFFFFF8) + b'IDAT' + b'\0' * 16)

    # A palette index past the end of the palette.
    rows = [bytes((0, 7))]
    write_png(os.path.join(out, 'bad_index.png'), 2, 1, 3, rows,
              palette=b'\xff\x00\x00\x00\xff\x00')


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(out, exist_ok=True)
    for f in (case_rgba, case_rgb, case_grey, case_grey_alpha, case_palette,
              case_stored, case_fixed, case_runs, case_big, case_one_pixel,
              case_colour_key, case_depths, case_bad):
        f(out)
    print('wrote PNGs to ' + out)


main()
