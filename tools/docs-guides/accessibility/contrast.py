"""WCAG 2.x contrast ratios for the colour pairs docs/ACCESSIBILITY.md quotes.

    python tools/docs-guides/accessibility/contrast.py
    python tools/docs-guides/accessibility/contrast.py "#b0b0b0" "#ffffff"
"""
import sys


def lin(c):
    c = c / 255.0
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4


def luminance(hex_):
    h = hex_.lstrip("#")
    r, g, b = (int(h[i:i + 2], 16) for i in (0, 2, 4))
    return 0.2126 * lin(r) + 0.7152 * lin(g) + 0.0722 * lin(b)


def ratio(a, b):
    la, lb = luminance(a), luminance(b)
    hi, lo = max(la, lb), min(la, lb)
    return (hi + 0.05) / (lo + 0.05)


PAIRS = [
    ("step 1 artist", "#b0b0b0", "#ffffff"),
    ("step 1 row text", "#444444", "#ffffff"),
    ("step 1 title", "#222222", "#ffffff"),
    ("step 1 star off (icon)", "#c8c8c8", "#eeeeee"),
    ("step 1 star on (icon)", "#e0b000", "#eeeeee"),
    ("step 1 play icon", "#ffffff", "#5b6ee1"),
    ("Material light onSurface/surface", "#1d1b20", "#fef7ff"),
    ("Material light onSurfaceVariant/surface", "#49454f", "#fef7ff"),
    ("Material dark onSurface/surface", "#e6e0e9", "#141218"),
    ("Material dark onSurfaceVariant/surface", "#cac4d0", "#141218"),
    ("Material light primary/surface", "#6750a4", "#fef7ff"),
    ("Material light onPrimary/primary", "#ffffff", "#6750a4"),
    ("Material dark onPrimary/primary", "#381e72", "#d0bcff"),
    ("Material light outline/surface", "#79747e", "#fef7ff"),
]

if __name__ == "__main__":
    if len(sys.argv) == 3:
        print(f"{ratio(sys.argv[1], sys.argv[2]):.2f}:1")
    else:
        for name, fg, bg in PAIRS:
            print(f"{name:42s} {fg} on {bg}  {ratio(fg, bg):5.2f}:1")
