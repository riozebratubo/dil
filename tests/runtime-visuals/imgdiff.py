#!/usr/bin/env python3
"""Compare two uncompressed BMPs, the format dil-preview --shot writes.

v7 stage 1 replaced ImGui's renderer with DIL's, and the bar it has to clear is
"screenshots before and after differ only in anti-aliased edge pixels". This
says how many pixels moved and by how much, and can write a map of where.

    python tests/runtime-visuals/imgdiff.py before.bmp after.bmp [--map out.bmp]
        [--threshold N]   pixels differing by more than N per channel are "big"
        [--region x0,y0,x1,y1]
"""
import argparse
import struct
import sys


def read_bmp(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"BM":
        raise SystemExit(f"{path}: not a BMP")
    off = struct.unpack_from("<I", data, 10)[0]
    w, h = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0]
    if bpp not in (24, 32):
        raise SystemExit(f"{path}: {bpp} bits per pixel is not handled")
    bottom_up = h > 0
    h = abs(h)
    stride = ((w * bpp // 8) + 3) & ~3
    px = bytearray(w * h * 3)
    for y in range(h):
        src = off + (h - 1 - y if bottom_up else y) * stride
        row = data[src:src + stride]
        for x in range(w):
            s = x * (bpp // 8)
            d = (y * w + x) * 3
            px[d] = row[s + 2]      # BMP is BGR
            px[d + 1] = row[s + 1]
            px[d + 2] = row[s]
    return w, h, px


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("before")
    ap.add_argument("after")
    ap.add_argument("--map")
    ap.add_argument("--threshold", type=int, default=16)
    ap.add_argument("--region")
    a = ap.parse_args()

    w0, h0, a0 = read_bmp(a.before)
    w1, h1, a1 = read_bmp(a.after)
    if (w0, h0) != (w1, h1):
        raise SystemExit(f"sizes differ: {w0}x{h0} vs {w1}x{h1}")

    x0, y0, x1, y1 = 0, 0, w0, h0
    if a.region:
        x0, y0, x1, y1 = (int(v) for v in a.region.split(","))

    total = 0
    changed = 0
    big = 0
    worst = 0
    hist = {}
    rows = {}
    diff = bytearray(w0 * h0 * 3)
    for y in range(y0, y1):
        for x in range(x0, x1):
            i = (y * w0 + x) * 3
            d = max(abs(a0[i + k] - a1[i + k]) for k in range(3))
            total += 1
            if d:
                changed += 1
                worst = max(worst, d)
                hist[d] = hist.get(d, 0) + 1
                if d > a.threshold:
                    big += 1
                    rows[y] = rows.get(y, 0) + 1
                v = min(255, d * 4)
                diff[i] = diff[i + 1] = diff[i + 2] = v

    print(f"{w0}x{h0}, compared {total} px in region {x0},{y0},{x1},{y1}")
    print(f"  differing at all : {changed} ({100.0 * changed / total:.2f}%)")
    print(f"  differing by >{a.threshold:<3}: {big} ({100.0 * big / total:.2f}%)")
    print(f"  worst channel    : {worst}")
    if hist:
        top = sorted(hist.items())[:6]
        print("  smallest deltas  : " + ", ".join(f"{d}:{n}" for d, n in top))
    if rows:
        worst_rows = sorted(rows.items(), key=lambda kv: -kv[1])[:8]
        print("  rows with the most big deltas: "
              + ", ".join(f"y={y}:{n}" for y, n in worst_rows))

    if a.map:
        stride = (w0 * 3 + 3) & ~3
        with open(a.map, "wb") as f:
            f.write(b"BM")
            f.write(struct.pack("<IHHI", 14 + 40 + stride * h0, 0, 0, 14 + 40))
            f.write(struct.pack("<IiiHHIIiiII", 40, w0, -h0, 1, 24, 0,
                                stride * h0, 2835, 2835, 0, 0))
            pad = b"\0" * (stride - w0 * 3)
            for y in range(h0):
                for x in range(w0):
                    i = (y * w0 + x) * 3
                    f.write(bytes((diff[i + 2], diff[i + 1], diff[i])))
                f.write(pad)
        print(f"  wrote {a.map}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
