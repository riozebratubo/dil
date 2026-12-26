"""Exact-text replacements in control files that keep each file's line endings.

    from edit_lib import sub
    sub("dil/controls/common/dialog.dil", "old text", "new text")

`old` must be in the file (once, unless count=0 for every one); a miss is printed
and counted, never passed over in silence. Paths are relative to the repository
this file is in, or absolute. Used by the by-hand part of a controls review's
fixes, where sed would strip CRLF (see tools/controls-audit).
"""
import os

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
misses = 0


def _path(p):
    return p if os.path.isabs(p) else os.path.join(ROOT, p.replace("/", os.sep))


def sub(path, old, new, count=1):
    global misses
    full = _path(path)
    raw = open(full, "rb").read()
    crlf = b"\r\n" in raw
    text = raw.decode("utf-8").replace("\r\n", "\n")
    n = text.count(old)
    if n == 0 or (count == 1 and n > 1):
        misses += 1
        print("MISS (%d found) %s: %s" % (n, path, old.strip().splitlines()[0][:80]))
        return False
    text = text.replace(old, new) if count == 0 else text.replace(old, new, count)
    if crlf:
        text = text.replace("\n", "\r\n")
    open(full, "wb").write(text.encode("utf-8"))
    return True


def report():
    print("done, %d miss(es)" % misses)
