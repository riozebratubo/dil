# The second opinion on encode-test's files: Python's zlib inflates the PNG's
# IDAT, and PIL decodes the PNGs and the JPEG -- decoders that share nothing
# with DIL's. Run from the directory encode-test.exe wrote into.
import struct
import sys
import zlib

from PIL import Image

failed = 0


def check(ok, what):
    global failed
    if not ok:
        failed += 1
        print('FAIL', what)


def idat(path):
    b = open(path, 'rb').read()
    i, out = 8, b''
    while i < len(b):
        n = struct.unpack('>I', b[i:i + 4])[0]
        t = b[i + 4:i + 8]
        if t == b'IDAT':
            out += b[i + 8:i + 8 + n]
        i += 12 + n
    return out


for name in ('encode-graph.png', 'encode-noise.png'):
    raw = zlib.decompress(idat(name))   # raises on a bad stream or Adler-32
    im = Image.open(name)
    im.load()
    check(im.mode == 'RGBA', name + ' mode ' + im.mode)

graph = Image.open('encode-graph.png').convert('RGBA').tobytes()
check(graph == open('encode-raw.bin', 'rb').read(), 'graph png pixels (PIL) exact')

jpg = Image.open('encode-grad.jpg')
jpg.load()
check(jpg.size == (257, 131), 'jpeg size (PIL)')

print('second opinion:', 'ok' if not failed else '%d failed' % failed)
sys.exit(1 if failed else 0)
