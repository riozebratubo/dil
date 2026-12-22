# Lists the names ending in '_' that generated code uses, split by where they
# are declared: only in a .dil.cpp (locals, parameters, file statics), or in a
# .dil.h too (members). Digits are folded to N, and names made from a .dil's own
# names (n_<id>_, <prop>_, set_<prop>, ...) are folded where they can be told.
# What the 2026-10-01 rename has to cover is the first list.
#
#   python tests/regress/fixes-1001/inventory.py <corpus-dir>
import collections
import glob
import os
import re
import sys

corpus = sys.argv[1]
ident = re.compile(r"\b[A-Za-z][A-Za-z0-9_]*_\b")
fold = lambda n: re.sub(r"\d+", "N", n)

in_cpp = collections.Counter()
in_h = collections.Counter()
for path in glob.glob(os.path.join(corpus, "*", "*.dil.cpp")):
    with open(path, encoding="utf-8", errors="replace") as f:
        text = f.read()
    # strings and comments are not code
    text = re.sub(r'"(?:\\.|[^"\\])*"', '""', text)
    text = re.sub(r"//[^\n]*", "", text)
    in_cpp.update(fold(m) for m in ident.findall(text))
for path in glob.glob(os.path.join(corpus, "*", "*.dil.h")):
    with open(path, encoding="utf-8", errors="replace") as f:
        text = f.read()
    text = re.sub(r'"(?:\\.|[^"\\])*"', '""', text)
    text = re.sub(r"//[^\n]*", "", text)
    in_h.update(fold(m) for m in ident.findall(text))

only_cpp = {n: c for n, c in in_cpp.items() if n not in in_h and not n.startswith("dil_")}
both = {n: c for n, c in in_cpp.items() if n in in_h and not n.startswith("dil_")}
print("== only in .cpp (%d names)" % len(only_cpp))
print(" ".join("%s(%d)" % (n, c) for n, c in sorted(only_cpp.items(), key=lambda kv: (-kv[1], kv[0]))))
short = {n: c for n, c in both.items() if len(n) <= 8}
print("== in .h too, 8 characters or fewer (%d names)" % len(short))
print(" ".join("%s(%d)" % (n, c) for n, c in sorted(short.items(), key=lambda kv: (-kv[1], kv[0]))))
