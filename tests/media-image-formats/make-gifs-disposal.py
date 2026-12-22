#!/usr/bin/env python3
"""GIF animations whose frames clear to the background (disposal 2) and put
back what was underneath (disposal 3), with references from Pillow: what
gif-stream-test checks the frame-at-a-time reader against.

    python tests/media-image-formats/make-gifs-disposal.py <out-dir>
"""
import os
import sys

from PIL import Image, ImageDraw, ImageSequence


def reference(path, out_dir, name):
    im = Image.open(path)
    frames, delays = 0, []
    for frame in ImageSequence.Iterator(im):
        with open(os.path.join(out_dir, f"{name}.{frames}.rgba"), "wb") as f:
            f.write(frame.convert("RGBA").tobytes())
        delays.append(frame.info.get("duration", 100))
        frames += 1
    with open(os.path.join(out_dir, f"{name}.txt"), "w", encoding="ascii") as f:
        f.write(f"{im.size[0]} {im.size[1]} {frames}\n")
        f.write(" ".join(str(int(d)) for d in delays) + "\n")
    return name


def frames(n, w, h):
    out = []
    for k in range(n):
        im = Image.new("P", (w, h), 0)
        im.putpalette([0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 0, 255, 255, 255] + [0] * 738)
        d = ImageDraw.Draw(im)
        d.rectangle([k * 6, k * 4, k * 6 + 14, k * 4 + 10], fill=1 + k % 5)
        d.ellipse([w - 20 - k * 3, 5, w - 5 - k * 3, 20], fill=1 + (k + 2) % 5)
        out.append(im)
    return out


def main():
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    made = []
    # A first frame that asks to be undone is where viewers part ways: Pillow
    # keeps it, browsers (and DIL) start the second frame from a clear canvas,
    # there being nothing before the first to put back. Frame 0 here keeps its
    # pixels (disposal 1) so the reference is not Pillow's reading of that.
    for name, disposal, transparency in [("dispose_bg", 2, None), ("dispose_prev", [1, 3, 3, 3, 3, 3], None),
                                         ("dispose_bg_tr", 2, 0), ("dispose_prev_tr", [1, 3, 3, 3, 3, 3], 0),
                                         ("dispose_mixed", [1, 3, 2, 3, 1, 2], 0)]:
        fr = frames(6, 60, 40)
        path = os.path.join(out, name + ".gif")
        kw = dict(save_all=True, append_images=fr[1:], duration=[50, 0, 70, 120, 30, 90],
                  loop=0, disposal=disposal, optimize=False)
        if transparency is not None:
            kw["transparency"] = transparency
        fr[0].save(path, **kw)
        made.append(reference(path, out, name))
    with open(os.path.join(out, "list.txt"), "w", encoding="ascii") as f:
        f.write("\n".join(made) + "\n")
    for m in made:
        print("made", m)


if __name__ == "__main__":
    main()
