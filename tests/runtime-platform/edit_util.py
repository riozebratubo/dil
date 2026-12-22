"""Shared helpers for the stage 6 patch scripts.

Every source file in this tree is CRLF or LF depending on who touched it last;
these read and write a file without changing which it is, so a patch shows up as
the lines it meant to change and nothing else.
"""
import io, os


def read(path):
    with open(path, 'rb') as f:
        raw = f.read()
    crlf = b'\r\n' in raw
    return raw.replace(b'\r\n', b'\n').decode('utf-8'), crlf


def write(path, text, crlf):
    data = text.encode('utf-8')
    if crlf:
        data = data.replace(b'\n', b'\r\n')
    with open(path, 'wb') as f:
        f.write(data)


def patch(path, fn):
    """fn(text) -> text. Returns True when the file actually changed."""
    text, crlf = read(path)
    out = fn(text)
    if out == text:
        return False
    write(path, out, crlf)
    return True
