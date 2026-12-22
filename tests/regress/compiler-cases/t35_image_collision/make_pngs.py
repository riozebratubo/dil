# Writes two 1x1 PNGs whose names differ only in a character the emitter
# sanitises to '_': "a-b.png" (red) and "a_b.png" (blue). The emitter names
# an embedded picture's blob after the sanitised path, so these collide.
import os, struct, zlib

def png(rgb):
    def chunk(tag, data):
        return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff)
    raw = b'\x00' + bytes(rgb) + b'\xff'
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 1, 1, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))

here = os.path.dirname(os.path.abspath(__file__))
open(os.path.join(here, 'a-b.png'), 'wb').write(png((255, 0, 0)))
open(os.path.join(here, 'a_b.png'), 'wb').write(png((0, 0, 255)))
print('wrote a-b.png (red) and a_b.png (blue)')
