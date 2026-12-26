"""Names a control file declares that nothing in dil/controls reads.

For every `property ... name`, `function name(` and `callback name(` in the
shipped controls: how many times the name is written anywhere in dil/controls
(as `name`, `.name`, `on<Name>Changed`, `on<Name>`, or the native spellings
`name()`, `set_name(`, `fn_name(`, `emit_name(`). One that is written once -- its
own declaration -- is a candidate: dead, unless it is public surface an app
reads (a `dil_` name never is).

    python tools/controls-audit/dead_scan.py            # dil_ names only (private by convention)
    python tools/controls-audit/dead_scan.py --all      # every name, public ones too
"""
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "dil", "controls"))
ALL = "--all" in sys.argv

files = {}
for d, _, names in os.walk(ROOT):
    for n in names:
        if n.endswith(".dil"):
            p = os.path.join(d, n)
            files[p] = open(p, encoding="utf-8").read()

# Comments do not count as a use.
code = {p: re.sub(r"//[^\n]*", "", t) for p, t in files.items()}
whole = "\n".join(code.values())

DECL = re.compile(r"^\s*(?:readonly\s+)?(?:property\s+[\w<>, ]+?\s+|function\s+|callback\s+|signal\s+)([A-Za-z_][\w.]*)\s*[:(]", re.M)
out = []
for p, t in sorted(code.items()):
    for m in DECL.finditer(t):
        name = m.group(1)
        if not ALL and not name.split(".")[-1].startswith("dil_"):
            continue
        flat = name.replace(".", "_")
        last = name.split(".")[-1]
        cap = flat[0].upper() + flat[1:]
        pats = [r"(?<![\w.])%s\b" % re.escape(name), r"\.%s\b" % re.escape(last), r"\b%s\b" % re.escape(flat),
                r"\bon%sChanged\b" % cap, r"\bon%s\b" % cap, r"\bset_%s\b" % flat, r"\bfn_%s\b" % flat,
                r"\bemit_%s\b" % flat]
        hits = set()
        for pat in pats:
            for h in re.finditer(pat, whole):
                hits.add(h.start())
        # Its own declaration is one hit (perhaps two spellings of it at one place).
        uses = len({h for h in hits})
        if uses <= 1:
            line = t.count("\n", 0, m.start()) + 1
            out.append("%s:%d  %s" % (os.path.relpath(p, ROOT).replace(os.sep, "/"), line, name))
print("\n".join(out) if out else "nothing declared and never read")
