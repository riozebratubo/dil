"""Side-by-side table of every `property` knob across the six DIL themes.

Usage: python -I theme_table.py <controls_dir> [knob-substring ...]
Prints: knob | material | material2 | materialyou | simple | fluent | cupertino
Values are the RHS of `property <type> <name>: <value>` (first line only).
"""
import os
import re
import sys

styles = ["material", "material2", "materialyou", "simple", "fluent", "cupertino"]
root = sys.argv[1]
filters = sys.argv[2:]

rx = re.compile(r"^\s*(?:readonly\s+)?property\s+(\w+)\s+([\w.]+)\s*:\s*(.*?)\s*$")

tables = {}
order = []
for s in styles:
    path = os.path.join(root, s, "theme.dil")
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = rx.match(line.rstrip("\r\n"))
            if not m:
                continue
            _typ, name, val = m.groups()
            val = re.sub(r"\s*//.*$", "", val)
            if name not in tables:
                tables[name] = {}
                order.append(name)
            tables[name][s] = val

w = 26
print("knob".ljust(w) + "".join(st.ljust(w) for st in styles))
for name in order:
    if filters and not any(fl.lower() in name.lower() for fl in filters):
        continue
    row = tables[name]
    cells = [row.get(s, "<MISSING>") for s in styles]
    print(name.ljust(w) + "".join(c[: w - 1].ljust(w) for c in cells))
missing = [(n, [s for s in styles if s not in tables[n]]) for n in order if len(tables[n]) < len(styles)]
if missing:
    print("\nKNOBS MISSING IN SOME THEME:")
    for n, ss in missing:
        print(f"  {n}: missing in {', '.join(ss)}")
