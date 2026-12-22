"""fixes-1019 runtime item 1: shoots samples/animationguide step 5 at frame 3
in the preview with the caches and partial redraw switched off one at a time,
to find which path draws rows 3..6 opaque. Prints the colour at the middle of
each row (opaque rows are #2b2540 / #24364a; fading ones are lighter)."""
import os
import subprocess
import sys

from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), *[".."] * 5))
EXE = os.path.join(ROOT, "build", "arm64-v8a-animationguide", "dil-preview", "bin", "dil-preview.exe")
OUT = os.path.join(os.path.dirname(__file__), "shots")
SCALE = 2.8125
TOP = 101

VARIANTS = {
    "default": ([], {}),
    "no-dynamic": (["--no-dynamic-paint-cache"], {}),
    "no-cache": (["--no-paint-cache"], {}),
    "no-partial": ([], {"DIL_NO_PARTIAL": "1"}),
    "no-incremental": (["--no-incremental-layout"], {}),
}

os.makedirs(OUT, exist_ok=True)
frames = int(sys.argv[1]) if len(sys.argv) > 1 else 3
for name, (args, env) in VARIANTS.items():
    bmp = os.path.join(OUT, f"{name}_f{frames}.bmp")
    e = dict(os.environ, **env)
    r = subprocess.run([EXE, "--zoom", "0.5", "--frame-time", "16ms", "--frames", str(frames), "--shot", bmp,
                        "--set", "step=5"] + args, cwd=ROOT, env=e, capture_output=True, text=True, timeout=120)
    if not os.path.exists(bmp):
        print(name, "failed", r.stdout[-400:], r.stderr[-400:])
        continue
    im = Image.open(bmp).convert("RGB")
    k = im.width / (1220 / SCALE)
    cols = []
    for i in range(6):
        y = int((TOP + 76 + 8 + 74 * i + 32) * k)
        x = int(60 * k)
        cols.append("%02x%02x%02x" % im.getpixel((x, min(y, im.height - 1))))
    print(f"{name:15s}", " ".join(cols))
