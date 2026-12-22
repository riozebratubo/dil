"""Frame strips for docs/ANIMATION.md, from the desktop preview.

Each picture in the guide is a row of moments of one animation. Every moment
is its own preview run with a fixed frame time (--frame-time 16ms), so frame
N always shows the same instant; the run draws N frames, writes a BMP and
exits. The BMPs are cropped and laid side by side into a PNG under
docs/images/animation/.

    python tools/docs-guides/animation/shots.py            # every strip
    python tools/docs-guides/animation/shots.py swipe      # one of them

Needs the preview built first:

    .\\tools\\preview.ps1 -Project samples\animationguide -BuildOnly -NoFont

Coordinates for --tap and --swipe are device pixels: dp * 2.8125 on the
preview's default device (the moto g86), which is what `scale` below is.
"""

import os
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
EXE = os.path.join(ROOT, "build", "arm64-v8a-animationguide", "dil-preview", "bin", "dil-preview.exe")
RAW = os.path.join(os.path.dirname(__file__), "shots")
OUT = os.path.join(ROOT, "docs", "images", "animation")

ZOOM = 0.5
SCALE = 2.8125           # device px per dp
SCREEN_DP = 1220 / SCALE  # the device's width in dp; the shot's px per dp
                          # is worked out from it, since the preview may
                          # shrink the zoom to fit the window
TOP = 101                # dp from the top of the screen to the page's content
FRAME_MS = 16


def px(dp):
    """dp -> device px, for --tap and --swipe."""
    return int(round(dp * SCALE))


def shoot(name, frames, extra):
    os.makedirs(RAW, exist_ok=True)
    bmp = os.path.join(RAW, f"{name}.bmp")
    args = [EXE, "--zoom", str(ZOOM), "--frame-time", f"{FRAME_MS}ms",
            "--frames", str(frames), "--shot", bmp] + extra
    r = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, timeout=120)
    if r.returncode != 0 or not os.path.exists(bmp):
        print(r.stdout, r.stderr)
        raise SystemExit(f"preview failed for {name}")
    return bmp


def strip(name, moments, extra, box_dp, labels):
    """One PNG: the crop `box_dp` (x0, y0, x1, y1 in dp from the screen's
    corner) at each frame count in `moments`, side by side, labelled."""
    tiles = []
    for i, n in enumerate(moments):
        bmp = shoot(f"{name}_{i}", n, extra)
        im = Image.open(bmp).convert("RGB")
        shot = im.width / SCREEN_DP
        x0, y0, x1, y1 = (int(round(v * shot)) for v in box_dp)
        tiles.append(im.crop((x0, y0, x1, y1)))

    gap, head = 8, 26
    w = sum(t.width for t in tiles) + gap * (len(tiles) - 1)
    h = tiles[0].height + head
    sheet = Image.new("RGB", (w, h), (255, 255, 255))
    draw = ImageDraw.Draw(sheet)
    try:
        font = ImageFont.truetype("segoeui.ttf", 15)
    except OSError:
        font = ImageFont.load_default()
    x = 0
    for t, label in zip(tiles, labels):
        sheet.paste(t, (x, head))
        draw.text((x + 4, 4), label, fill=(60, 60, 70), font=font)
        x += t.width + gap
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, f"{name}.png")
    sheet.save(path)
    print("wrote", path)


def ms(frames_after, start):
    return f"{(frames_after) * FRAME_MS} ms"


# --tap-delay is measured on the wall clock, not on --frame-time's, so with
# its default (0.25 s) the frame a gesture starts on depends on how fast the
# machine draws. --tap-delay 0 starts it on the first frame: pressed two
# frames in and released four after that, so the click is frame 7.
NOW = ["--tap-delay", "0"]
TAP_FRAME = 7


def fade():
    moments = [2, 8, 14, 22, 45]
    strip("fade_in", moments, [], (40, TOP + 30, 400, TOP + 230),
          [f"frame {n} ({n * FRAME_MS} ms)" for n in moments])


def spring():
    tap = NOW + ["--set", "step=2", "--tap", f"{px(200)},{px(TOP + 70)}"]
    after = [0, 6, 12, 20, 30, 70]
    strip("spring_open", [TAP_FRAME + a for a in after], tap, (16, TOP + 16, 420, TOP + 390),
          [f"+{a * FRAME_MS} ms" for a in after])


def swipe():
    # A slow drag of 200 dp over 1.5 s, then the fling and the next card.
    x, y = 208, TOP + 64 + 90
    # A tap on empty space first, so the swipe starts once the page --set
    # opened has been laid out (a gesture from frame 1 lands on the old page).
    drag = NOW + ["--set", "step=3", "--tap", f"{px(200)},{px(TOP + 420)}",
                  "--swipe", f"{px(x)},{px(y)},{px(x + 200)},{px(y)},1500"]
    start = 12
    moments = [start, start + 40, start + 80, start + 98, start + 110, start + 140]
    labels = ["at rest", "dragging", "dragging", "let go", "next card", "settled"]
    strip("swipe_away", moments, drag, (0, TOP + 30, 434, TOP + 300), labels)


def pages():
    tap = NOW + ["--set", "step=4", "--tap", f"{px(200)},{px(TOP + 84)}"]
    after = [0, 4, 8, 12, 16, 30]
    strip("page_transition", [TAP_FRAME + a for a in after], tap, (0, TOP, 434, TOP + 420),
          [f"+{a * FRAME_MS} ms" for a in after])


def lists():
    first = ["--set", "step=5"]
    moments = [3, 7, 11, 16, 40]
    strip("list_populate", moments, first, (0, TOP, 434, TOP + 520),
          [f"frame {n}" for n in moments])


ALL = {"fade": fade, "spring": spring, "swipe": swipe, "pages": pages, "lists": lists}

if __name__ == "__main__":
    for k in (sys.argv[1:] or ALL.keys()):
        ALL[k]()
