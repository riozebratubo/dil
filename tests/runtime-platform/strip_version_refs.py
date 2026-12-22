# Takes the mechanical build-version mentions out of the product code's
# comments; version_refs.py lists what is left for a person to reword.
#
#   python tests/runtime-platform/strip_version_refs.py        # rewrite the files
#   python tests/runtime-platform/strip_version_refs.py --dry  # say what would change
#
# Mechanical means one of:
#   // v10: a grouped property ...      -> // A grouped property ...
#   // v9 stage 3: ...                  -> // ...
#   // v8 stage 4. A positioner's ...   -> // A positioner's ...
#   // v9 stage 5.                      -> the line goes, when that is all it says
#   foo();   // v9 stage 5              -> foo();
#   ... and `Transition` (v8.3).        -> ... and `Transition`.
# The same inside the comments dil_emit.cpp writes into generated code.
import os, re, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import edit_util
import version_refs

V = r'v(?:1[0-2]|[2-9])(?:\.\d)?(?:\s+stages?\s+\d+(?:\s*(?:and|,|-|to)\s*\d+)*)?'

LEAD_COLON = re.compile(r'^(?P<pre>\s*(?://|#|\*)\s*|.*?"\s*//\s*)(?P<tag>' + V + r')\s*:\s*(?P<rest>.*)$')
LEAD_DOT   = re.compile(r'^(?P<pre>\s*(?://|#)\s*)(?P<tag>' + V + r')(?:\s+\w+)?\s*[.,]\s*(?P<rest>.*)$')
TRAIL      = re.compile(r'^(?P<code>.*?\S)\s*//\s*(?:' + V + r')\s*$')
PAREN      = re.compile(r'\s*\((?:' + V + r')\)')
# ...and a tag opening a comment that follows code: `Element,  // v10: an ...`
MID_COLON  = re.compile(r'^(?P<pre>.*?\S\s*(?://|#)\s*)(?P<tag>' + V + r')\s*:\s*(?P<rest>\S.*)$')

# What looks like a version and is not DIL's: APK signature schemes, Windows'
# DPI awareness, and paths to the tools each version left behind.
NOT_OURS = re.compile(r'signing|signs|Per-monitor v2|tools[/\\]dil-v|dil-v\d+[/\\]')
ALONE      = re.compile(r'^\s*(?://|#)\s*(?:' + V + r')(?:\s+\w+)?\s*[.:]?\s*$')


def cap(s):
    """The sentence now starts where the tag was: capitalise its first word --
    unless that word is code (onBackPressed, dil::i18n, x_off), which keeps its
    spelling."""
    m = re.match(r'[a-z]+', s)
    if not m:
        return s
    nxt   = s[m.end():m.end() + 1]
    after = s[m.end() + 1:m.end() + 2]
    if nxt and (nxt.isalnum() or nxt in ':(_[<>' or (nxt == '.' and after.isalnum())):
        return s
    return s[:1].upper() + s[1:]


def fix_line(line):
    if NOT_OURS.search(line):
        return line
    if ALONE.match(line):
        return None                          # nothing but the tag: the line goes
    m = LEAD_COLON.match(line)
    if m and (m.group('rest') or '').strip():
        return m.group('pre') + cap(m.group('rest'))
    m = LEAD_DOT.match(line)
    if m and m.group('rest').strip() and not m.group('rest').startswith(('"', "'")):
        return m.group('pre') + cap(m.group('rest'))
    m = TRAIL.match(line)
    if m and '//' not in m.group('code').split('"')[-1]:
        return m.group('code')
    m = MID_COLON.match(line)
    if m:
        return m.group('pre') + m.group('rest')
    return PAREN.sub('', line)


def main(dry):
    hits = version_refs.scan()
    by_file = {}
    for p, n, _ in hits:
        by_file.setdefault(p, set()).add(n)

    changed = 0
    for path, nums in sorted(by_file.items()):
        text, crlf = edit_util.read(path)
        lines = text.split('\n')
        out = []
        for i, line in enumerate(lines, 1):
            if i not in nums:
                out.append(line)
                continue
            new = fix_line(line)
            if new != line:
                changed += 1
                if dry:
                    print('%s:%d\n  - %s\n  + %s' % (path, i, line.strip(),
                                                      '(removed)' if new is None else new.strip()))
            if new is not None:
                out.append(new)
        if not dry:
            edit_util.write(path, '\n'.join(out), crlf)
    print('%d line(s) %s' % (changed, 'would change' if dry else 'changed'))


if __name__ == '__main__':
    main('--dry' in sys.argv)
