#!/usr/bin/env python3
"""Prints the colour description in a HEIC's HEVC sequence parameter set
(VUI: video_full_range_flag, colour_primaries, transfer, matrix_coeffs), and
the container's colr nclx box: what a decoder that ignores one or the other
would see. A probe, kept for the HEIC-on-Windows colour investigation.

    python tests/media-image-formats/hevc-vui.py <file.heic>...
"""
import struct
import sys


class Bits:
    def __init__(self, data):
        # Emulation prevention bytes (00 00 03) out first.
        out, zeros = bytearray(), 0
        for b in data:
            if zeros >= 2 and b == 3:
                zeros = 0
                continue
            out.append(b)
            zeros = zeros + 1 if b == 0 else 0
        self.d, self.p = bytes(out), 0

    def u(self, n):
        v = 0
        for _ in range(n):
            v = (v << 1) | ((self.d[self.p >> 3] >> (7 - (self.p & 7))) & 1)
            self.p += 1
        return v

    def ue(self):
        z = 0
        while self.u(1) == 0:
            z += 1
        return (1 << z) - 1 + self.u(z)


def sps_vui(nal):
    b = Bits(nal[2:])           # past the two-byte NAL header
    b.u(4)                      # vps id
    max_sub = b.u(3)
    b.u(1)
    b.u(96)                     # general profile/tier/level
    if max_sub:
        flags = [(b.u(1), b.u(1)) for _ in range(max_sub)]
        for _ in range(max_sub, 8):
            b.u(2)
        for pp, lp in flags:
            if pp:
                b.u(88)
            if lp:
                b.u(8)
    b.ue()
    chroma = b.ue()
    if chroma == 3:
        b.u(1)
    w, h = b.ue(), b.ue()
    if b.u(1):
        [b.ue() for _ in range(4)]
    b.ue(); b.ue(); b.ue()
    sub_info = b.u(1)
    for _ in range(0 if sub_info else max_sub, max_sub + 1):
        b.ue(); b.ue(); b.ue()
    b.ue(); b.ue(); b.ue(); b.ue(); b.ue(); b.ue()
    if b.u(1):
        if b.u(1):
            return "scaling lists: not followed"
    b.u(1); b.u(1)
    if b.u(1):
        b.u(4); b.u(4); b.ue(); b.ue(); b.u(1)
    if b.ue():
        return "short-term reference sets: not followed"
    if b.u(1):
        return "long-term references: not followed"
    b.u(1); b.u(1)
    if not b.u(1):
        return f"{w}x{h} chroma {chroma}: no VUI"
    if b.u(1):
        if b.u(8) == 255:
            b.u(32)
    if b.u(1):
        b.u(1)
    if not b.u(1):
        return f"{w}x{h} chroma {chroma}: VUI without a video signal type"
    b.u(3)
    full = b.u(1)
    if not b.u(1):
        return f"{w}x{h} chroma {chroma}: full range {full}, no colour description"
    return f"{w}x{h} chroma {chroma}: full range {full}, primaries {b.u(8)} transfer {b.u(8)} matrix {b.u(8)}"


for path in sys.argv[1:]:
    data = open(path, "rb").read()
    i = data.find(b"hvcC")
    p = i + 4 + 22
    n = data[p]
    p += 1
    out = []
    for _ in range(n):
        typ = data[p] & 0x3F
        cnt = struct.unpack(">H", data[p + 1:p + 3])[0]
        p += 3
        for _ in range(cnt):
            ln = struct.unpack(">H", data[p:p + 2])[0]
            nal = data[p + 2:p + 2 + ln]
            p += 2 + ln
            if typ == 33:
                out.append("SPS " + sps_vui(nal))
    j = data.find(b"colrnclx")
    if j > 0:
        pr, tr, mx = struct.unpack(">HHH", data[j + 8:j + 14])
        out.append(f"colr nclx primaries {pr} transfer {tr} matrix {mx} full {data[j + 14] >> 7}")
    print(path, "|", "; ".join(out))
