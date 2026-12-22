#!/usr/bin/env python3
"""v8 stage 5 in the preview: how many frames a screen asks for, idle and not.

    python tests/runtime-anim-states/measure_idle.py

Each run draws a fixed number of frames at --frame-time 16ms and writes
--dump-inspect, whose `need` line has a character per frame: '.' a frame no one
needed, 'd' one a deadline or input needed, 'n' one that asked for the next.
    idle     the layout page, untouched for 10 s: after start-up, nothing asks
             for the next frame; the one-second clock and the three-second timer
             are the only deadlines (the picture the second one asks for is on a
             page that is not showing, so nothing decodes it)
    moving   the animation page, whose dots move for as long as it shows: every
             frame asks for the next
    tapped   the layout page, Add tapped once: frames are asked for while the
             new copy drops in, 450 ms, and then not
Results go to build/v8-shots/s5-*.txt.
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DIR = os.path.join(ROOT, "build", "v8-shots")
FRAME = 0.016


def run(name, frames, extra):
    dump = os.path.join(DIR, f"s5-{name}.txt")
    cmd = ["powershell", "-NoProfile", "-File", os.path.join(ROOT, "tools", "preview.ps1"),
           "-NoBuild", "--zoom", "0.371", "--no-panel", "--frame-time", "16ms",
           "--frames", str(frames), "--dump-inspect", dump,
           "--shot", os.path.join(DIR, f"s5-{name}.bmp")] + extra
    subprocess.run(cmd, cwd=ROOT, check=True, capture_output=True)
    text = open(dump, encoding="utf-8").read()
    counts = re.search(r"scheduling drawn (\d+) needed (\d+) asked (\d+)", text)
    log = re.search(r"^need (\S*)$", text, re.M).group(1)
    return tuple(int(x) for x in counts.groups()), log


def runs_of(log, ch):
    """(start, length) of each run of `ch`."""
    out, i = [], 0
    while i < len(log):
        if log[i] != ch:
            i += 1
            continue
        j = i
        while j < len(log) and log[j] == ch:
            j += 1
        out.append((i, j - i))
        i = j
    return out


def main():
    os.makedirs(DIR, exist_ok=True)
    ok = True
    lines = []

    (drawn, needed, asked), log = run("idle", 625, ["--set", "page=6"])
    settle = 150   # 2.4 s: start-up, and the picture asked for at 3 s is later
    asks = runs_of(log, "n")
    late_asks = [(s, n) for s, n in asks if s >= settle]
    deadlines = [i for i, c in enumerate(log) if c == "d" and i >= settle]
    gaps = [b - a for a, b in zip(deadlines, deadlines[1:])]
    lines.append(f"idle: {drawn} drawn, {needed} needed, {asked} asked for the next")
    lines.append(f"      asked in runs {asks}")
    lines.append(f"      after {settle * FRAME:.1f} s: runs asking {late_asks}; frames needed by a "
                 f"deadline or input at {[round(i * FRAME, 2) for i in deadlines]}")
    idle_stretch = max((n for s, n in runs_of(log, ".") if s >= settle), default=0)
    lines.append(f"      the longest stretch no frame was needed: {idle_stretch} frames "
                 f"({idle_stretch * FRAME:.2f} s)")
    # Only the clock -- one frame a second, 62 or 63 frames apart -- once the
    # three-second timer, which fires beside its third tick, is past; and
    # nothing asking for the next.
    clock = [i for i in deadlines if i * FRAME > 3.05]
    gaps = [b - a for a, b in zip(clock, clock[1:])]
    ok &= all(61 <= g <= 64 for g in gaps) and len(gaps) >= 5
    ok &= len([i for i in deadlines if 2.9 <= i * FRAME <= 3.05]) == 2
    ok &= not late_asks
    ok &= idle_stretch >= 60

    (drawn, needed, asked), log = run("moving", 200, ["--set", "page=5"])
    lines.append(f"moving: {drawn} drawn, {needed} needed, {asked} asked for the next; "
                 f"'.' frames: {log.count('.')}")
    ok &= asked >= drawn - 2 and log.count(".") == 0

    (drawn, needed, asked), log = run("tapped", 120, ["--set", "page=6", "--tap", "102,1466"])
    asks = runs_of(log, "n")
    lines.append(f"tapped: {drawn} drawn, {needed} needed, {asked} asked; asked in runs {asks}")
    # The finger is down from frame 17 to 21 (timeHeld grows while it is), and
    # the drop takes 450 ms, 28 frames, after the release: one run of asks.
    tap_runs = [(s, n) for s, n in asks if 15 <= s <= 25]
    ok &= len(tap_runs) == 1 and 30 <= tap_runs[0][1] <= 36
    ok &= all(15 <= s <= 25 for s, n in asks if s > 10)

    text = "\n".join(lines)
    print(text)
    with open(os.path.join(DIR, "s5-summary.txt"), "w") as f:
        f.write(text + "\n")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
