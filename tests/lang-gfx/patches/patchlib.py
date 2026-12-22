"""Shared helper for the graphics work patch scripts.

patch(rel, pairs): each pair is (old, new[, count]). An edit whose `new` text is
already present is skipped, so a script can be re-run safely. (The first
version of g1_sema.py checked `old not in s`, which is wrong when `new`
contains `old`; see undo_double().)
"""
import pathlib

root = pathlib.Path(__file__).resolve().parents[3]


def _load(rel):
    p = root / rel
    s = p.read_bytes().decode('utf-8')
    return p, s, ('\r\n' if '\r\n' in s else '\n')


def patch(rel, pairs):
    p, s, nl = _load(rel)
    for old, new, *cnt in pairs:
        old = old.replace('\n', nl)
        new = new.replace('\n', nl)
        n = cnt[0] if cnt else 1
        # Already applied: the new text is there and the old one is not. (When
        # `new` contains `old`, `old` is always there; then only `new` counts.)
        if new in s and (old in new or old not in s):
            continue
        assert s.count(old) == n, (rel, old[:100], s.count(old))
        s = s.replace(old, new)
    p.write_bytes(s.encode('utf-8'))


def undo_double(rel, pairs):
    """Collapses an edit that was applied twice back to once."""
    p, s, nl = _load(rel)
    fixed = 0
    for old, new, *cnt in pairs:
        old = old.replace('\n', nl)
        new = new.replace('\n', nl)
        if old not in new:
            continue
        double = new.replace(old, new, 1)
        while double in s:
            s = s.replace(double, new, 1)
            fixed += 1
    p.write_bytes(s.encode('utf-8'))
    return fixed
