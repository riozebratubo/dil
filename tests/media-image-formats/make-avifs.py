#!/usr/bin/env python3
"""Makes the AVIFs avif-test decodes, and the reference each is held to.

Two sets:

  * pictures Pillow writes (libavif over aom): every chroma subsampling, both
    ranges, alpha, premultiplied alpha, odd sizes, an animation;
  * the AOM conformance files in build/avif-conformance (download list in
    avif-test.ps1): 10 and 12 bits, monochrome, grids, rotation, mirroring,
    the clean aperture, film grain, the identity matrix, sequences.

The reference is what Pillow (libavif over dav1d) decodes -- the AV1 decode is
the same to the bit, so only YUV-to-RGB and chroma upsampling may differ, and
the test asks for a PSNR, not an exact match. Pillow does not apply the clean
aperture (clap) where browsers and DIL do, so the reference is cropped to it
here, by a reading of the box independent of DIL's. For the orientation files
the conformance set's own PNGs are checked too: those were made from the
source picture, before compression, so their bar is lower.

    python tests/media-image-formats/make-avifs.py <out-dir> [<conformance-dir>]

Each line of <out-dir>/list.txt: name frames width height min_psnr file
"""
import math
import os
import shutil
import struct
import sys

from PIL import Image, ImageDraw, ImageSequence


def photo(w, h, seed=0):
    im = Image.new("RGB", (w, h))
    px = im.load()
    for y in range(h):
        for x in range(w):
            r = int(127 + 127 * math.sin((x + seed) / 9.0) * math.cos(y / 13.0))
            g = (x * 255 // max(1, w - 1) + seed * 13) % 256
            b = (y * 255 // max(1, h - 1)) % 256
            px[x, y] = (r, g, b)
    if w >= 8 and h >= 8:
        d = ImageDraw.Draw(im)
        d.rectangle([w // 5, h // 4, w // 2, h // 2], fill=(250, 30, 30))
        d.ellipse([w // 2, h // 3, w - 3, h - 3], outline=(0, 0, 0), width=3)
    return im


def with_alpha(im):
    w, h = im.size
    a = Image.new("L", (w, h))
    ap = a.load()
    for y in range(h):
        for x in range(w):
            ap[x, y] = max(0, min(255, int(255 * x / max(1, w - 1)) + (y % 11) * 4 - 20))
    out = im.convert("RGBA")
    out.putalpha(a)
    return out


def boxes(data, start, end):
    p = start
    while p + 8 <= end:
        size, = struct.unpack(">I", data[p:p + 4])
        typ = data[p + 4:p + 8].decode("latin-1")
        hdr = 8
        if size == 1:
            size, = struct.unpack(">Q", data[p + 8:p + 16])
            hdr = 16
        elif size == 0:
            size = end - p
        yield typ, p + hdr, p + size
        p += size


def transforms_of_primary(data):
    """The primary item's (clap, irot, imir): clap as (w, h, x, y) or None,
    irot in quarter turns anticlockwise, imir 0/1 or None. A reading of the
    file's meta box written for this script alone, so it checks DIL's."""
    for typ, b, e in boxes(data, 0, len(data)):
        if typ != "meta":
            continue
        primary, props, assoc = None, [], {}
        for t2, b2, e2 in boxes(data, b + 4, e):
            if t2 == "pitm":
                v = data[b2]
                primary = struct.unpack(">H" if v == 0 else ">I", data[b2 + 4:b2 + (6 if v == 0 else 8)])[0]
            elif t2 == "iprp":
                for t3, b3, e3 in boxes(data, b2, e2):
                    if t3 == "ipco":
                        props = list(boxes(data, b3, e3))
                    elif t3 == "ipma":
                        v, flags = data[b3], int.from_bytes(data[b3 + 1:b3 + 4], "big")
                        n, = struct.unpack(">I", data[b3 + 4:b3 + 8])
                        p = b3 + 8
                        for _ in range(n):
                            if v < 1:
                                item, = struct.unpack(">H", data[p:p + 2]); p += 2
                            else:
                                item, = struct.unpack(">I", data[p:p + 4]); p += 4
                            k = data[p]; p += 1
                            idx = []
                            for _ in range(k):
                                if flags & 1:
                                    idx.append(struct.unpack(">H", data[p:p + 2])[0] & 0x7FFF); p += 2
                                else:
                                    idx.append(data[p] & 0x7F); p += 1
                            assoc[item] = idx
        size = clap = None
        irot, imir = 0, None
        for i in assoc.get(primary, []):
            t, pb, pe = props[i - 1]
            if t == "ispe":
                size = struct.unpack(">II", data[pb + 4:pb + 12])
            elif t == "clap":
                clap = struct.unpack(">IIIIiIiI", data[pb:pb + 32])
            elif t == "irot":
                irot = data[pb] & 3
            elif t == "imir":
                imir = data[pb] & 1
        rect = None
        if clap and size:
            wn, wd, hn, hd, xn, xd, yn, yd = clap
            cw, ch = wn / wd, hn / hd
            x = xn / xd + (size[0] - cw) / 2
            y = yn / yd + (size[1] - ch) / 2
            if cw == int(cw) and ch == int(ch) and x == int(x) and y == int(y):
                rect = (int(cw), int(ch), int(x), int(y))
        return rect, irot, imir
    return None, 0, None


def write_reference(path, out_dir, name, min_psnr, transforms=(None, 0, None)):
    """Pillow's decode, with what Pillow leaves out applied the way MIAF
    orders it: the clean aperture, then the rotation, then the mirror."""
    clap, irot, imir = transforms
    im = Image.open(path)
    frames = 0
    for frame in ImageSequence.Iterator(im):
        rgba = frame.convert("RGBA")
        if clap:
            cw, ch, x, y = clap
            rgba = rgba.crop((x, y, x + cw, y + ch))
        if irot:
            rgba = rgba.rotate(90 * irot, expand=True)   # Pillow turns anticlockwise too
        # ISO/IEC 23008-12:2022: axis 0 swaps top and bottom, 1 left and right
        # (what the Link-U files were made to).
        if imir == 0:
            rgba = rgba.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        elif imir == 1:
            rgba = rgba.transpose(Image.Transpose.FLIP_LEFT_RIGHT)
        with open(os.path.join(out_dir, f"{name}.{frames}.rgba"), "wb") as f:
            f.write(rgba.tobytes())
        size = rgba.size
        frames += 1
    return f"{name} {frames} {size[0]} {size[1]} {min_psnr} {name}.avif"


def png_reference(png, out_dir, name, min_psnr):
    im = Image.open(png).convert("RGBA")
    with open(os.path.join(out_dir, f"{name}.0.rgba"), "wb") as f:
        f.write(im.tobytes())
    return im.size


def main():
    out = sys.argv[1]
    conf = sys.argv[2] if len(sys.argv) > 2 else None
    os.makedirs(out, exist_ok=True)
    lines = []

    def save(name, im, min_psnr=38, **kw):
        path = os.path.join(out, name + ".avif")
        im.save(path, "AVIF", **kw)
        lines.append(write_reference(path, out, name, min_psnr))

    save("p_420", photo(96, 64), quality=80)
    save("p_444", photo(97, 61, 3), quality=80, subsampling="4:4:4")
    save("p_422", photo(65, 40, 5), quality=80, subsampling="4:2:2")
    save("p_400", photo(64, 48, 7).convert("L"), quality=80)
    save("p_limited", photo(80, 50, 9), quality=80, range="limited")
    save("p_odd", photo(33, 17, 2), quality=90)
    save("p_tiny", photo(1, 1), quality=90)
    save("p_alpha", with_alpha(photo(70, 45, 4)), quality=85)
    save("p_alpha_prem", with_alpha(photo(70, 45, 4)), quality=85, alpha_premultiplied=True, min_psnr=30)

    frames = [with_alpha(photo(48, 32, k * 6)) for k in range(4)]
    path = os.path.join(out, "p_anim.avif")
    frames[0].save(path, "AVIF", save_all=True, append_images=frames[1:], duration=[40, 80, 120, 60], quality=80)
    lines.append(write_reference(path, out, "p_anim", 36))

    if conf and os.path.isdir(conf):
        for f in sorted(os.listdir(conf)):
            if not f.endswith(".avif"):
                continue
            name = "c_" + f[:-5].replace(".", "_")
            src = os.path.join(conf, f)
            shutil.copyfile(src, os.path.join(out, name + ".avif"))
            with open(src, "rb") as fh:
                data = fh.read()
            lines.append(write_reference(os.path.join(out, name + ".avif"), out, name, 36,
                                         transforms_of_primary(data)))
            # The Link-U orientation files undo, when shown, what was done to
            # the picture before it was encoded: shown, each is the original
            # (or, cropped, kimono.crop.png), the README says.
            if f.startswith("kimono"):
                png = os.path.join(conf, "kimono.crop.png" if ".crop" in f else "kimono.png")
                pname = name + "_vs_png"
                w, h = png_reference(png, out, pname, 25)
                shutil.copyfile(src, os.path.join(out, pname + ".avif"))
                lines.append(f"{pname} 1 {w} {h} 25 {pname}.avif")

    with open(os.path.join(out, "list.txt"), "w", encoding="ascii") as f:
        f.write("\n".join(lines) + "\n")
    for l in lines:
        print("made", l)


if __name__ == "__main__":
    main()
