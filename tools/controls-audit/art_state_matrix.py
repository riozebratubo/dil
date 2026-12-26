#!/usr/bin/env python3
"""Which state each style's art file actually draws.

For every art file under dil/controls/<style>/ (everything but theme.dil), list
the properties it declares at its root and whether each is read anywhere else
in the file. A property that is declared and never read is a state the control
hands in and the style does not draw (a focus that shows nothing, a disabled
look that is the enabled one...). Printed as one table per art file, a column
per style.

    python tools/controls-audit/art_state_matrix.py [controls-dir]
"""
import os
import re
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
    os.path.dirname(__file__), "..", "..", "dil", "controls")
SKIP = {"common", "audio", "inbound", "nav", "tray"}

DECL = re.compile(r"^\s{4}(?:readonly\s+)?property\s+[\w<>, ]+?\s+([\w.]+)\s*(?::|$)")


def strip_comments(text):
    out = []
    for line in text.splitlines():
        i = line.find("//")
        out.append(line if i < 0 else line[:i])
    return "\n".join(out)


def audit(path):
    with open(path, encoding="utf-8") as f:
        text = strip_comments(f.read())
    m = re.search(r"^\s*id:\s*(\w+)", text, re.M)
    rid = m.group(1) if m else "art"
    props = {}
    for line in text.splitlines():
        d = DECL.match(line)
        if d and "readonly" not in line:
            props[d.group(1)] = False
    for name in props:
        flat = name.replace(".", "_")
        uses = len(re.findall(r"\b%s\.%s\b" % (re.escape(rid), re.escape(flat)), text))
        props[name] = uses > 0
    return props


def main():
    styles = sorted(d for d in os.listdir(ROOT)
                    if os.path.isdir(os.path.join(ROOT, d)) and d not in SKIP)
    files = {}
    for s in styles:
        # the style's own files, then those of the styles it stands on (base.txt)
        chain = [s]
        for at in chain:
            b = os.path.join(ROOT, at, "base.txt")
            base = open(b).read().split()[:1] if os.path.exists(b) else []
            if base and base[0] not in chain and len(chain) < 8:
                chain.append(base[0])
        for at in chain:
            for fn in sorted(os.listdir(os.path.join(ROOT, at))):
                if fn.endswith(".dil") and fn != "theme.dil" and s not in files.get(fn, {}):
                    files.setdefault(fn, {})[s] = audit(os.path.join(ROOT, at, fn))
    for fn in sorted(files):
        per = files[fn]
        names = sorted({n for p in per.values() for n in p})
        print("== %s" % fn)
        print("%-18s %s" % ("", " ".join("%-6s" % s[:6] for s in styles)))
        for n in names:
            cells = []
            for s in styles:
                if s not in per:
                    cells.append("  .   ")
                elif n not in per[s]:
                    cells.append("  -   ")
                else:
                    cells.append(" used " if per[s][n] else " UNUSD")
            print("%-18s %s" % (n, " ".join(cells)))
        print()


if __name__ == "__main__":
    main()
