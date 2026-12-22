#!/usr/bin/env python3
"""Exact-text replacement that does not care about a file's line endings.

The tree mixes LF and CRLF files, and a search string written with LF silently
fails to match a CRLF file -- quietly, which is the dangerous part. This reads a
file byte-for-byte, converts the search and replacement to whatever that file
uses, and refuses to write anything if the search text is not there exactly once
(or `count` times).

    from patch import edit
    edit("path/to/file.cpp", OLD, NEW)          # must occur exactly once
    edit("path/to/file.cpp", OLD, NEW, count=3) # exactly three times
"""
from __future__ import annotations


def _crlf(path: str) -> bool:
    with open(path, "rb") as f:
        return b"\r\n" in f.read()


def edit(path: str, old: str, new: str, count: int = 1) -> None:
    crlf = _crlf(path)
    with open(path, encoding="utf-8", newline="") as f:
        s = f.read()
    if crlf:
        old = old.replace("\n", "\r\n")
        new = new.replace("\n", "\r\n")
    # Run twice, an edit whose new text keeps the old one would apply again and
    # duplicate what it added. Refuse instead.
    if new != old and old in new and s.count(new) >= count:
        raise SystemExit(path + ": this edit is already applied:" + chr(10) + new[:400])
    found = s.count(old)
    if found != count:
        raise SystemExit(
            f"{path}: found the search text {found} time(s), wanted {count}\n"
            f"--- searched for ---\n{old[:400]}"
        )
    s = s.replace(old, new)
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(s)
    print(f"patched {path}")
