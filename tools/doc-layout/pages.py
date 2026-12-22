"""Page counts and lengths of one set of layout records against another.

    python pages.py OLD_EXPECTED NEW_EXPECTED

Each argument is a tests/snapshots/doc/expected folder (or a scratch copy's).
"""
import collections
import pathlib
import sys

old_root, new_root = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
totals = collections.defaultdict(lambda: [0, 0, 0, 0, 0, 0])
for old in sorted(old_root.rglob("*.txt")):
    rel = old.relative_to(old_root)
    new = new_root / rel
    if rel.name == "positions.txt" or not new.exists():
        continue
    a = old.open(encoding="utf-8", errors="replace").readline().split()
    b = new.open(encoding="utf-8", errors="replace").readline().split()
    t = totals[(rel.parts[0], old.stem.rsplit(".", 1)[-1])]
    for i, v in enumerate((1, int(a[1]), int(b[1]), int(a[5]), int(b[5]), int(a[1] != b[1]))):
        t[i] += v
for (group, cfg), (n, pa, pb, la, lb, moved) in sorted(totals.items()):
    print(f"{group:12} {cfg}: chapters {n:3}, pages {pa:5} -> {pb:5} ({moved} chapters differ), length {la} -> {lb}")
