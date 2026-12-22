"""samples/calculator's app icon, drawn from code: the app's aurora (violet,
cyan, magenta lights over near-black) behind a glowing magenta-to-violet "=",
the app's equals key.

    python tools/calculator/make-icon.py

Writes into samples/calculator/:
  icon.png                      1024 px rounded tile, transparent corners
                                (Linux, macOS)
  icon-256.png                  the same at 256 px, Windows' largest icon
                                size (dilc embeds the PNG whole in the .ico)
  icon-ios.png                  1024 px full-bleed square, opaque (iOS masks it)
  res/mipmap-*/ic_launcher.webp Android's legacy launcher icon, 48..192 px
  res/mipmap-*/ic_launcher_adaptive_back.webp / _fore.webp
                                Android 8+ adaptive layers, 108 dp
  res/mipmap-anydpi-v26/ic_launcher.xml

Android's are WebP (minSdk 24 reads it, alpha included): the aurora's smooth
gradients cost 20x less than as PNG, and a 256-colour PNG bands visibly.
"""
import glob
import os
import numpy as np
from PIL import Image, ImageFilter

ROOT = os.path.join(os.path.dirname(__file__), "..", "..", "samples", "calculator")
N = 1024


def aurora(n):
    """The background: soft lights over near-black, as aurora.dil draws it."""
    y, x = np.mgrid[0:n, 0:n] / float(n)
    col = np.zeros((n, n, 3))
    col[:] = (0.027, 0.024, 0.060)

    def light(cx, cy, r, rgb, k):
        d = np.sqrt((x - cx) ** 2 + (y - cy) ** 2)
        f = np.clip(1 - d / r, 0, 1) ** 2
        col[:] += np.array(rgb)[None, None, :] * (k * f)[..., None]

    light(0.22, 0.20, 0.80, (0.36, 0.16, 0.95), 0.75)
    light(0.85, 0.32, 0.65, (0.05, 0.75, 0.95), 0.55)
    light(0.60, 0.92, 0.75, (0.95, 0.20, 0.85), 0.55)
    light(0.10, 0.95, 0.50, (0.10, 0.85, 0.65), 0.25)
    v = np.clip(1.15 - np.sqrt((x - 0.5) ** 2 + (y - 0.45) ** 2) * 0.9, 0.55, 1.0)
    col *= v[..., None]
    return Image.fromarray((np.clip(col, 0, 1) * 255).astype(np.uint8), "RGB").convert("RGBA")


def rounded_mask(n, radius, inset=0):
    """Anti-aliased rounded-rectangle alpha, drawn at 4x and scaled down."""
    s = 4
    big = n * s
    y, x = np.mgrid[0:big, 0:big] + 0.5
    lo, hi = inset * s, big - inset * s
    r = radius * s
    cx = np.clip(x, lo + r, hi - r)
    cy = np.clip(y, lo + r, hi - r)
    inside = ((x - cx) ** 2 + (y - cy) ** 2 <= r * r) & (x >= lo) & (x <= hi) & (y >= lo) & (y <= hi)
    m = Image.fromarray((inside * 255).astype(np.uint8), "L")
    return m.resize((n, n), Image.LANCZOS)


def capsule(n, x0, x1, y0, y1):
    """Anti-aliased alpha of a bar with round ends, in an n x n picture."""
    yy, xx = np.mgrid[0:n, 0:n] + 0.5
    r = (y1 - y0) / 2.0
    cy = (y0 + y1) / 2.0
    cx = np.clip(xx, x0 + r, x1 - r)
    d = np.sqrt((xx - cx) ** 2 + (yy - cy) ** 2)
    return np.clip(r - d + 0.5, 0, 1)


def equals(n, scale=1.0):
    """The '=': two round-ended bars in the equals key's magenta-to-violet
    gradient, over a magenta glow and a wider violet one. Transparent elsewhere."""
    bar_w, bar_h, gap = 0.50 * scale, 0.105 * scale, 0.085 * scale
    a = np.zeros((n, n))
    for dy in (-(gap + bar_h) / 2, (gap + bar_h) / 2):
        y0 = n * (0.5 + dy - bar_h / 2)
        a = np.maximum(a, capsule(n, n * (0.5 - bar_w / 2), n * (0.5 + bar_w / 2), y0, y0 + n * bar_h))

    y, x = np.mgrid[0:n, 0:n] / float(n)
    t = np.clip(x + y - 0.5, 0, 1)[..., None]                    # 135 degrees
    rgb = (1 - t) * np.array((1.0, 0.24, 0.95)) + t * np.array((0.48, 0.30, 1.0))
    out = np.zeros((n, n, 4))
    out[..., :3] = rgb
    out[..., 3] = a
    bars = Image.fromarray((out * 255).astype(np.uint8), "RGBA")

    shape = Image.fromarray((a * 255).astype(np.uint8), "L")
    layer = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    for blur, colour, gain in ((0.12, (139, 92, 255), 1.2), (0.05, (255, 61, 242), 1.6)):
        g = shape.filter(ImageFilter.GaussianBlur(n * blur)).point(lambda v, k=gain: int(min(255, v * k)))
        glow = Image.new("RGBA", (n, n), colour + (0,))
        glow.putalpha(g)
        layer = Image.alpha_composite(layer, glow)
    return Image.alpha_composite(layer, bars)


def tile(n, corner=0.225, inset=0.0, opaque=False):
    bg = aurora(n)
    pic = Image.alpha_composite(bg, equals(n))
    if opaque:
        return pic.convert("RGB")
    mask = rounded_mask(n, int(n * corner * (1 - 2 * inset)), int(n * inset))
    pic.putalpha(mask)
    return pic


def main():
    os.makedirs(ROOT, exist_ok=True)
    big = tile(N)
    big.save(os.path.join(ROOT, "icon.png"))
    big.resize((256, 256), Image.LANCZOS).save(os.path.join(ROOT, "icon-256.png"), optimize=True)
    tile(N, opaque=True).save(os.path.join(ROOT, "icon-ios.png"))

    # Android: legacy icons (rounded tile with the usual margin) and the
    # adaptive layers (108 dp; the middle 72 dp is what every mask shows).
    dens = {"mdpi": 1, "hdpi": 1.5, "xhdpi": 2, "xxhdpi": 3, "xxxhdpi": 4}
    legacy = tile(N, inset=0.04)
    back = aurora(N)
    fore = equals(N, scale=72 / 108 * 1.1)
    def webp(im, path):
        im.save(path, "WEBP", quality=90, method=6)

    for name, k in dens.items():
        d = os.path.join(ROOT, "res", "mipmap-" + name)
        os.makedirs(d, exist_ok=True)
        for old in glob.glob(os.path.join(d, "*.png")):
            os.remove(old)                       # PNGs from before: one format per name
        webp(legacy.resize((int(48 * k), int(48 * k)), Image.LANCZOS), os.path.join(d, "ic_launcher.webp"))
        s = int(108 * k)
        webp(back.resize((s, s), Image.LANCZOS), os.path.join(d, "ic_launcher_adaptive_back.webp"))
        webp(fore.resize((s, s), Image.LANCZOS), os.path.join(d, "ic_launcher_adaptive_fore.webp"))
    d = os.path.join(ROOT, "res", "mipmap-anydpi-v26")
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "ic_launcher.xml"), "w", newline="\n") as f:
        f.write('<?xml version="1.0" encoding="utf-8"?>\n'
                '<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">\n'
                '  <background android:drawable="@mipmap/ic_launcher_adaptive_back"/>\n'
                '  <foreground android:drawable="@mipmap/ic_launcher_adaptive_fore"/>\n'
                '</adaptive-icon>\n')
    print("icon written")


if __name__ == "__main__":
    main()
