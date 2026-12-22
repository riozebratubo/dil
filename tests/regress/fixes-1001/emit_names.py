# Lists every name ending in '_' written inside a string literal of a C++
# source (the names dil_emit.cpp puts into generated code), with the lines
# each is on. C++ is lexed properly enough for this: comments, character
# literals and raw strings are skipped or read as what they are.
#
#   python tests/regress/fixes-1001/emit_names.py dil/compiler/dil_emit.cpp [name_...]
#
# With names given, prints each line that writes one of them instead.
import collections
import re
import sys

path = sys.argv[1]
only = set(sys.argv[2:])
src = open(path, encoding="utf-8").read()

lits = []   # (line, text)
i, line, n = 0, 1, len(src)
while i < n:
    c = src[i]
    if c == "\n":
        line += 1
        i += 1
    elif src.startswith("//", i):
        j = src.find("\n", i)
        i = n if j < 0 else j
    elif src.startswith("/*", i):
        j = src.find("*/", i)
        j = n if j < 0 else j + 2
        line += src.count("\n", i, j)
        i = j
    elif c == "R" and src.startswith('R"', i):
        m = re.match(r'R"([^(]*)\(', src[i:])
        close = ")" + m.group(1) + '"'
        j = src.find(close, i)
        lits.append((line, src[i + len(m.group(0)):j]))
        line += src.count("\n", i, j)
        i = j + len(close)
    elif c == "'":
        j = i + 1
        while src[j] != "'":
            j += 2 if src[j] == "\\" else 1
        i = j + 1
    elif c == '"':
        j = i + 1
        while src[j] != '"':
            j += 2 if src[j] == "\\" else 1
        lits.append((line, src[i + 1:j]))
        i = j + 1
    else:
        i += 1

name = re.compile(r"(?<![A-Za-z0-9_])([A-Za-z][A-Za-z0-9_]*_)(?![A-Za-z0-9_])")
where = collections.defaultdict(list)
for ln, text in lits:
    for m in name.findall(text):
        where[m].append(ln)

if only:
    lines = src.split("\n")
    for nm in sorted(only):
        for ln in sorted(set(where.get(nm, []))):
            print("%s:%d: %s" % (nm, ln, lines[ln - 1].strip()[:170]))
else:
    for nm, lns in sorted(where.items(), key=lambda kv: (-len(kv[1]), kv[0])):
        print("%s(%d)" % (nm, len(lns)), end=" ")
    print()
