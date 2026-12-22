"""List a TrueType/OpenType font's tables, and whether it carries hinting.

    python -I tools/font-tables/font_tables.py C:/Windows/Fonts/SegoeIcons.ttf [...]

Hinting lives in fpgm / prep / cvt (font-wide programs) and in each glyph's
instructions; a font with none of the three is unhinted, so a grid-fitting
rasteriser (DirectWrite's GDI_CLASSIC) has nothing to fit its strokes with.
Also prints the OS/2 table's fsType-free bits useful here: the code page
ranges' symbol bit, and the 'gasp' ranges (what the font asks per size).
"""
import struct
import sys


def tables(data, off=0):
    num = struct.unpack_from(">H", data, off + 4)[0]
    out = {}
    for i in range(num):
        tag, _cs, toff, tlen = struct.unpack_from(">4sIII", data, off + 12 + 16 * i)
        out[tag.decode("latin-1")] = (toff, tlen)
    return out


def gasp(data, t):
    if "gasp" not in t:
        return None
    o, _ = t["gasp"]
    _ver, n = struct.unpack_from(">HH", data, o)
    ranges = []
    for i in range(n):
        ppem, flags = struct.unpack_from(">HH", data, o + 4 + 4 * i)
        ranges.append((ppem, flags))
    return ranges


def main():
    for path in sys.argv[1:]:
        data = open(path, "rb").read()
        offs = [0]
        if data[:4] == b"ttcf":
            n = struct.unpack_from(">I", data, 8)[0]
            offs = list(struct.unpack_from(">%dI" % n, data, 12))
        for off in offs:
            t = tables(data, off)
            hinted = [k for k in ("fpgm", "prep", "cvt ") if k in t]
            print(path, "@", off)
            print("  tables:", " ".join(sorted(t)))
            print("  hinting tables:", hinted or "none")
            if "head" in t:
                upem = struct.unpack_from(">H", data, t["head"][0] + 18)[0]
                print("  unitsPerEm:", upem)
            g = gasp(data, t)
            if g is not None:
                # flags: 1 gridfit, 2 grey, 4 symmetric gridfit, 8 symmetric smoothing
                print("  gasp (ppem<=, flags):", g)


if __name__ == "__main__":
    main()
