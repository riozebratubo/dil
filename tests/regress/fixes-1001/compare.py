# Compares two corpora (corpus.py): the code two dilc builds wrote for the same
# inputs. With --renamed, every `dil_<x>_` is read as `<x>_` on both sides
# first, so a build that only gave locals their dil_ prefix compares equal --
# which is the proof that the rename changed nothing else.
#
#   python tests/regress/fixes-1001/compare.py <before> <after> [--renamed] [--show N]
import glob
import os
import re
import sys

before, after = sys.argv[1], sys.argv[2]
renamed = "--renamed" in sys.argv
show = int(sys.argv[sys.argv.index("--show") + 1]) if "--show" in sys.argv else 3

strip = re.compile(r"\bdil_([A-Za-z0-9]+_)\b")


def read(path, base):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
    except OSError:
        return None
    # #line names the generated file itself
    text = text.replace(os.path.abspath(base).replace("\\", "/"), "<corpus>")
    if renamed:
        text = strip.sub(r"\1", text)
        # the one local that took another name on the way: a copy just made
        # was `made_`, beside a bool the function already called dil_made_
        text = re.sub(r"\bnew_\b", "made_", text)
    return text.replace("\r\n", "\n")


same = differ = missing = 0
shown = 0
verdicts = {}
for path in sorted(glob.glob(os.path.join(before, "*", "*.dil.*"))):
    rel = os.path.relpath(path, before)
    a, b = read(path, before), read(os.path.join(after, rel), after)
    if b is None:
        missing += 1
        continue
    if a == b:
        same += 1
        continue
    differ += 1
    stem = os.path.basename(rel)
    verdicts.setdefault(stem, []).append(os.path.dirname(rel))
    if shown < show:
        shown += 1
        la, lb = a.split("\n"), b.split("\n")
        print("--- %s (%d -> %d lines)" % (rel, len(la), len(lb)))
        k = 0
        for x, y in zip(la, lb):
            if x != y:
                print("  - " + x.strip()[:200])
                print("  + " + y.strip()[:200])
                k += 1
                if k >= 4:
                    break

print("%d the same, %d differ, %d missing from the second" % (same, differ, missing))
for stem, apps in sorted(verdicts.items())[:60]:
    print("  %s  (%s)" % (stem, ", ".join(apps[:4]) + (" ..." if len(apps) > 4 else "")))
