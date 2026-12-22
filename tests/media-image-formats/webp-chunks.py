#!/usr/bin/env python3
"""Lists a WebP's chunks: what a test file actually exercises.

    python tests/media-image-formats/webp-chunks.py <file.webp>...
"""
import struct
import sys


def chunks(data, start, end, depth):
    p = start
    while p + 8 <= end:
        tag = data[p:p + 4].decode("latin-1")
        n = struct.unpack("<I", data[p + 4:p + 8])[0]
        body = data[p + 8:p + 8 + n]
        info = ""
        if tag == "VP8X":
            info = f"flags={body[0]:#04x} canvas={1 + int.from_bytes(body[4:7], 'little')}x{1 + int.from_bytes(body[7:10], 'little')}"
        elif tag == "ANMF":
            x, y = 2 * int.from_bytes(body[0:3], "little"), 2 * int.from_bytes(body[3:6], "little")
            w, h = 1 + int.from_bytes(body[6:9], "little"), 1 + int.from_bytes(body[9:12], "little")
            dur = int.from_bytes(body[12:15], "little")
            fl = body[15]
            info = f"at {x},{y} {w}x{h} {dur} ms {'noblend' if fl & 2 else 'blend'} {'dispose-bg' if fl & 1 else 'keep'}"
        elif tag == "ALPH":
            info = f"method={body[0] & 3} filter={(body[0] >> 2) & 3} pre={(body[0] >> 4) & 3}"
        elif tag == "VP8L":
            v = struct.unpack("<I", body[1:5])[0]
            info = f"{(v & 0x3fff) + 1}x{((v >> 14) & 0x3fff) + 1} alpha={(v >> 28) & 1}"
        elif tag == "VP8 ":
            info = f"{int.from_bytes(body[6:8], 'little') & 0x3fff}x{int.from_bytes(body[8:10], 'little') & 0x3fff}"
        print("  " * depth + f"{tag} {n} {info}")
        if tag == "ANMF":
            chunks(data, p + 8 + 16, p + 8 + n, depth + 1)
        p += 8 + n + (n & 1)


for path in sys.argv[1:]:
    with open(path, "rb") as f:
        data = f.read()
    print(path)
    chunks(data, 12, len(data), 1)
