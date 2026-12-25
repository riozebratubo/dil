#!/usr/bin/env python3
"""WCAG contrast of colour pairs, with alpha laid over a background first.

    python contrast.py "#8e8e99@0.7" "#24242e"          fg (at 70 %) on bg
    python contrast.py "#000000@0.5" "#000000" "#1c1c1e"  fg on each bg
    python contrast.py -f pairs.txt                      lines: name fg bg

A colour is #rrggbb, #aarrggbb (DIL's order) or #rrggbb@alpha. Text wants
4.5:1 (3:1 when large), a control's own outline or mark 3:1.
"""
import sys


def parse(text):
    alpha = 1.0
    if "@" in text:
        text, a = text.split("@", 1)
        alpha = float(a)
    h = text.lstrip("#")
    if len(h) == 8:
        alpha *= int(h[0:2], 16) / 255.0
        h = h[2:]
    return tuple(int(h[i:i + 2], 16) / 255.0 for i in (0, 2, 4)), alpha


def over(fg, alpha, bg):
    return tuple(f * alpha + b * (1.0 - alpha) for f, b in zip(fg, bg))


def luminance(rgb):
    def lin(c):
        return c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4
    r, g, b = (lin(c) for c in rgb)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(fg_text, bg_text):
    bg, _ = parse(bg_text)
    fg, alpha = parse(fg_text)
    shown = over(fg, alpha, bg)
    a, b = luminance(shown), luminance(bg)
    hi, lo = max(a, b), min(a, b)
    return (hi + 0.05) / (lo + 0.05), shown


def hexof(rgb):
    return "#" + "".join("%02x" % round(c * 255) for c in rgb)


def main(argv):
    if len(argv) >= 2 and argv[0] == "-f":
        for line in open(argv[1], encoding="utf-8"):
            parts = line.split()
            if len(parts) < 3 or parts[0].startswith("//"):
                continue
            ratio, shown = contrast(parts[-2], parts[-1])
            print("%-46s %-14s on %-9s = %-8s %5.2f:1" % (" ".join(parts[:-2]), parts[-2], parts[-1], hexof(shown), ratio))
        return 0
    if len(argv) < 2:
        print(__doc__)
        return 2
    for bg in argv[1:]:
        ratio, shown = contrast(argv[0], bg)
        print("%s on %s = %s  %.2f:1" % (argv[0], bg, hexof(shown), ratio))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
