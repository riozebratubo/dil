#!/usr/bin/env python3
"""Runs tree-sitter-dil over every .dil in the repository and shows what it
cannot parse: one line per distinct offending source line, with the file and
position, so a grammar change can be judged by the corpus and not by the
handful of files at hand.

    python zed/tools/grammar-errors.py            # summary + first 60 distinct lines
    python zed/tools/grammar-errors.py 200        # ...first 200
    python zed/tools/grammar-errors.py --files    # just the failing files

The corpus is `git ls-files '*.dil'` outside build/. Requires `npm install` in
zed/tree-sitter-dil (the tree-sitter CLI) and a C compiler on PATH.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
GRAMMAR = os.path.join(ROOT, "zed", "tree-sitter-dil")


def corpus():
    out = subprocess.run(["git", "ls-files", "*.dil"], cwd=ROOT, capture_output=True, text=True).stdout
    return [os.path.join(ROOT, p) for p in out.split("\n") if p and not p.startswith("build/")]


def main():
    files_only = "--files" in sys.argv
    limit = 60
    for a in sys.argv[1:]:
        if a.isdigit():
            limit = int(a)

    files = corpus()
    listing = os.path.join(GRAMMAR, ".corpus-files.txt")
    with open(listing, "w") as f:
        f.write("\n".join(files))

    npx = "npx.cmd" if os.name == "nt" else "npx"
    run = subprocess.run([npx, "tree-sitter", "parse", "-q", "--paths", listing],
                         cwd=GRAMMAR, capture_output=True, text=True, encoding="utf8", errors="replace")
    if run.returncode != 0 and "Parse:" not in run.stdout:
        # The grammar did not even load (a compile error in scanner.c, say).
        print(run.stdout + run.stderr)
        sys.exit(2)
    bad = 0
    shown = set()
    for line in (run.stdout + run.stderr).split("\n"):
        m = re.match(r"(.*?)\s+Parse:.*?\((ERROR|MISSING)[^\[]*\[(\d+), (\d+)\]", line)
        if not m:
            continue
        bad += 1
        path, row, col = m.group(1), int(m.group(3)), int(m.group(4))
        if files_only:
            print(os.path.relpath(path, ROOT))
            continue
        try:
            src = open(path, encoding="utf8", errors="replace").read().split("\n")
        except OSError:
            continue
        text = src[row].strip()[:120] if row < len(src) else ""
        if text in shown or len(shown) >= limit:
            continue
        shown.add(text)
        print("%-44s %4d:%-3d | %s" % (os.path.relpath(path, ROOT)[-44:], row + 1, col, text))
    print("\n%d of %d files do not parse cleanly" % (bad, len(files)))


if __name__ == "__main__":
    main()
