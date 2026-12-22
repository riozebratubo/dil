"""Proposed preset palettes for DIL's predefined-colour picker.

"good" is 20 hand-tuned OKLCH colours; "lightgood" and "pastelgood" are derived
from it in OKLCH (same hue, raised lightness, lowered chroma), gamut-clipped to
sRGB by lowering chroma. "simple" is plain CSS colours.

    python tools/colorpicker/palettes.py          # prints JSON
"""
import json
import math

# name, L, C, h   (OKLCH)
GOOD = [
    ("Red",      0.62, 0.20,  25),
    ("Orange",   0.70, 0.17,  50),
    ("Amber",    0.79, 0.16,  75),
    ("Yellow",   0.87, 0.17,  97),
    ("Lime",     0.79, 0.18, 128),
    ("Green",    0.66, 0.16, 148),
    ("Emerald",  0.64, 0.13, 166),
    ("Teal",     0.62, 0.10, 190),
    ("Cyan",     0.71, 0.12, 214),
    ("Sky",      0.66, 0.14, 240),
    ("Blue",     0.56, 0.18, 262),
    ("Indigo",   0.50, 0.19, 280),
    ("Violet",   0.57, 0.20, 298),
    ("Purple",   0.52, 0.19, 320),
    ("Fuchsia",  0.62, 0.22, 336),
    ("Pink",     0.70, 0.16, 356),
    ("Rose",     0.60, 0.19,  12),
    ("Brown",    0.52, 0.08,  55),
    ("Slate",    0.53, 0.03, 255),
    ("Graphite", 0.36, 0.01, 260),
]

SIMPLE = [
    ("White", "#FFFFFF"), ("Gray", "#808080"), ("Black", "#000000"),
    ("Red", "#FF0000"), ("Orange", "#FFA500"), ("Yellow", "#FFFF00"),
    ("Green", "#008000"), ("Cyan", "#00FFFF"), ("Blue", "#0000FF"),
    ("Purple", "#800080"), ("Magenta", "#FF00FF"), ("Brown", "#A52A2A"),
]


def oklab_to_linear(L, a, b):
    l_ = L + 0.3963377774 * a + 0.2158037573 * b
    m_ = L - 0.1055613458 * a - 0.0638541728 * b
    s_ = L - 0.0894841775 * a - 1.2914855480 * b
    l, m, s = l_ ** 3, m_ ** 3, s_ ** 3
    return (4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
            -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
            -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s)


def lch_linear(L, C, h):
    r = math.radians(h)
    return oklab_to_linear(L, C * math.cos(r), C * math.sin(r))


def in_gamut(rgb, eps=1e-4):
    return all(-eps <= v <= 1 + eps for v in rgb)


def clip(L, C, h):
    if in_gamut(lch_linear(L, C, h)):
        return C
    lo, hi = 0.0, C
    for _ in range(40):
        mid = (lo + hi) / 2
        if in_gamut(lch_linear(L, mid, h)):
            lo = mid
        else:
            hi = mid
    return lo


def to_hex(L, C, h):
    C = clip(L, C, h)
    out = []
    for v in lch_linear(L, C, h):
        v = min(1.0, max(0.0, v))
        v = 12.92 * v if v <= 0.0031308 else 1.055 * v ** (1 / 2.4) - 0.055
        out.append(round(v * 255))
    return "#%02X%02X%02X" % tuple(out)


def light(L, C, h):
    # Lighter, still clearly coloured: a tint for chips, tags, highlights.
    return (max(L, 0.84 if h not in range(80, 110) else 0.93), C * 0.55, h)


def pastel(L, C, h):
    # Soft: high lightness, low chroma, all hues at one level.
    return (0.91 if h not in range(80, 110) else 0.95, min(C, 0.055) if C > 0.02 else C, h)


def build():
    return {
        "simple": [{"name": n, "hex": x} for n, x in SIMPLE],
        "good": [{"name": n, "hex": to_hex(L, C, h)} for n, L, C, h in GOOD],
        "lightgood": [{"name": n, "hex": to_hex(*light(L, C, h))} for n, L, C, h in GOOD],
        "pastelgood": [{"name": n, "hex": to_hex(*pastel(L, C, h))} for n, L, C, h in GOOD],
    }


if __name__ == "__main__":
    print(json.dumps(build(), indent=1))
