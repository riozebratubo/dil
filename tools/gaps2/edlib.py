# Shared helper for the edit scripts: exact replacements that
# respect the target file's own line endings (some files are CRLF, most LF),
# and are idempotent (a replacement already applied is skipped).
import sys


def edit(path, pairs, must=True):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for old, new in pairs:
        old = old.replace('\r\n', '\n').replace('\n', nl)
        new = new.replace('\r\n', '\n').replace('\n', nl)
        if old in s and not (old in new and new in s):
            s = s.replace(old, new, 1)
            continue
        if old not in s and new in s:
            continue
        if old not in s:
            if must:
                sys.exit(path + ' missing: ' + old[:160])
            continue
        # old is inside new and new is there already: applied before.
    open(path, 'w', encoding='utf-8', newline='').write(s)


def insert_before_last(path, marker, text):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    text = text.replace('\r\n', '\n').replace('\n', nl)
    if text in s:
        return
    i = s.rfind(marker)
    if i < 0:
        sys.exit(path + ' no marker ' + marker)
    s = s[:i] + text + s[i:]
    open(path, 'w', encoding='utf-8', newline='').write(s)


def write(path, text):
    open(path, 'w', encoding='utf-8', newline='\n').write(text)
