# Lists every mention of a DIL build version (v4, v9 stage 3, v7.1, ...) in the
# comments of the product code -- dil/, src/, ui/, samples/, the CMake files and
# build.ps1 -- so they can be taken out: DIL is 1.0, and the vN versions were
# how it was built, not releases anyone has.
#
#   python tests/runtime-platform/version_refs.py            # every mention, by file
#   python tests/runtime-platform/version_refs.py --count    # how many, by file
#
# Only comments are looked at (and, in dil_emit.cpp, the comments it writes
# into generated code), since v0, v1 and v2 are also variable names.
import os, re, sys

ROOTS = ['dil', 'src', 'ui', 'samples']
FILES = ['CMakeLists.txt', 'build.ps1']
EXTS  = ('.cpp', '.h', '.dil', '.txt', '.cmake', '.ps1', '.java', '.py')
SKIP  = ('third_party',)

# A version as the plans wrote them: v2 to v12, with an optional .n and an
# optional "stage n". Not v0/v1 (variables), not v8a (an ABI).
VER = re.compile(r'(?<![A-Za-z0-9_])v(1[0-2]|[2-9])(\.\d)?(?:\s+stages?\s+\d+(?:\s*(?:and|,|-|to)\s*\d+)*)?(?![A-Za-z0-9_])')


def comment_part(line, ext):
    """The comment on a line, or ''. Good enough for this code base: a //
    (or #, for CMake and PowerShell) outside a string literal."""
    marks = ['//'] if ext in ('.cpp', '.h', '.dil', '.java') else ['#']
    in_str = False
    i = 0
    while i < len(line):
        c = line[i]
        if c == '\\' and in_str:
            i += 2
            continue
        if c == '"':
            in_str = not in_str
        elif not in_str:
            for m in marks:
                if line.startswith(m, i):
                    return line[i:]
        i += 1
    # A line inside a /* */ block, or a line of a <# #> PowerShell help block.
    s = line.lstrip()
    if s.startswith('*') or s.startswith('/*'):
        return line
    return ''


def emitted_comment(line):
    """dil_emit.cpp writes comments into the code it generates, as C++ string
    literals: `o << "    // v10: ..."`. Those count too."""
    return ' '.join(re.findall(r'"([^"]*//[^"]*)"', line))


def files():
    for f in FILES:
        if os.path.exists(f):
            yield f
    for root in ROOTS:
        for dp, dn, fn in os.walk(root):
            if any(s in dp.replace('\\', '/').split('/') for s in SKIP):
                continue
            for f in fn:
                if f.endswith(EXTS):
                    yield os.path.join(dp, f)


def scan():
    out = []
    for path in files():
        ext = os.path.splitext(path)[1] or '.txt'
        in_block = False
        with open(path, encoding='utf-8', errors='replace') as fh:
            for n, line in enumerate(fh, 1):
                text = line.rstrip('\n')
                if ext == '.ps1':
                    if '<#' in text: in_block = True
                    part = text if in_block else comment_part(text, ext)
                    if '#>' in text: in_block = False
                else:
                    part = comment_part(text, ext)
                    if path.endswith('dil_emit.cpp'):
                        part += ' ' + emitted_comment(text)
                if part and VER.search(part):
                    out.append((path, n, text))
    return out


if __name__ == '__main__':
    hits = scan()
    if '--count' in sys.argv:
        by = {}
        for p, _, _ in hits:
            by[p] = by.get(p, 0) + 1
        for p in sorted(by, key=lambda k: -by[k]):
            print('%5d  %s' % (by[p], p))
        print('%5d  total' % len(hits))
    else:
        for p, n, t in hits:
            print('%s:%d: %s' % (p, n, t.strip()))
