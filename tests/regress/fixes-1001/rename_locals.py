# Gives names the emitter writes into generated code a dil_ prefix, on the
# lines a spec lists: `name_` becomes `dil_name_` wherever it stands as a whole
# name inside a string literal of the C++ source, unless a '.' or '->' comes
# straight before it (then it is a member reached through something).
#
# A literal that *starts* with the name is left alone unless the line is
# written with a '!' -- "r_->" is a local, but `el.var + "r_"` is the tail of a
# member's name, and only reading the line says which.
#
#   python tests/regress/fixes-1001/rename_locals.py <file.cpp> <spec.txt> [--dry]
#
# The spec: one `name_: 12 40-44 !57` per line, '#' comments. Line numbers
# are the file's as it stands (a rename never adds or removes a line).
import re
import sys

path, spec_path = sys.argv[1], sys.argv[2]
dry = "--dry" in sys.argv

spec = {}   # line -> [(name, start_ok)]
for raw in open(spec_path, encoding="utf-8"):
    raw = raw.split("#", 1)[0].strip()
    if not raw:
        continue
    name, rest = raw.split(":", 1)
    for part in rest.split():
        ok = part.startswith("!")
        part = part.lstrip("!")
        a, _, b = part.partition("-")
        for ln in range(int(a), int(b or a) + 1):
            spec.setdefault(ln, []).append((name.strip(), ok))

src = open(path, encoding="utf-8", newline="").read()

# The string literals, by position: (start, end) of each body.
lits = []
i, n, line = 0, len(src), 1
line_of = {}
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
    elif src.startswith('R"', i):
        m = re.match(r'R"([^(]*)\(', src[i:])
        close = ")" + m.group(1) + '"'
        j = src.find(close, i)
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
        lits.append((i + 1, j, line))
        i = j + 1
    else:
        i += 1

out, last, changed, skipped = [], 0, 0, []
for start, end, ln in lits:
    todo = spec.get(ln)
    if not todo:
        continue
    body = src[start:end]
    for name, start_ok in todo:
        pat = re.compile(r"(?<![A-Za-z0-9_.>])" + re.escape(name) + r"(?![A-Za-z0-9_])")

        def sub(m, body=body, name=name, start_ok=start_ok, ln=ln):
            global changed
            if m.start() == 0 and not start_ok:
                skipped.append((ln, name))
                return m.group(0)
            changed += 1
            return "dil_" + name
        body = pat.sub(sub, body)
    out.append(src[last:start])
    out.append(body)
    last = end
out.append(src[last:])

print("%d names renamed on %d lines" % (changed, len(spec)))
for ln, name in skipped:
    print("  left alone, at the start of a literal: %s on line %d" % (name, ln))
if not dry:
    open(path, "w", encoding="utf-8", newline="").write("".join(out))
