#!/usr/bin/env python3
"""Theme tokens, style against style.

1. Tokens a control reads (`Theme.name` in dil/controls/common and in the
   style's own art) that the style's theme.dil does not define: a compile
   error waiting for the first app that uses that control under that style.
2. Tokens one style defines and another does not.
3. Tokens a style defines that nothing in dil/controls reads (other themes'
   own right-hand sides included).

    python tools/controls-audit/theme_tokens.py [controls-dir] [--dead]
"""
import os
import re
import sys

args = [a for a in sys.argv[1:] if not a.startswith("--")]
ROOT = args[0] if args else os.path.join(os.path.dirname(__file__), "..", "..", "dil", "controls")
SKIP = {"common", "audio", "inbound", "nav", "tray"}
DEAD = "--dead" in sys.argv

REF = re.compile(r"\bTheme\.([A-Za-z_]\w*)")
DEF = re.compile(r"^\s*(?:readonly\s+)?property\s+[\w<>, ]+?\s+([A-Za-z_]\w*)\s*(?::|$)", re.M)
FUN = re.compile(r"^\s*function\s+([A-Za-z_]\w*)\s*\(", re.M)


def strip(text):
    return "\n".join(l if l.find("//") < 0 else l[:l.find("//")] for l in text.splitlines())


def read(path):
    with open(path, encoding="utf-8") as f:
        return strip(f.read())


def refs_in(folder, skip_theme=True):
    out = {}
    for dp, _, fns in os.walk(folder):
        for fn in fns:
            if not fn.endswith(".dil") or (skip_theme and fn == "theme.dil"):
                continue
            for m in REF.finditer(read(os.path.join(dp, fn))):
                out.setdefault(m.group(1), set()).add(fn)
    return out


def main():
    styles = sorted(d for d in os.listdir(ROOT)
                    if os.path.isdir(os.path.join(ROOT, d)) and d not in SKIP
                    and os.path.exists(os.path.join(ROOT, d, "theme.dil")))
    shared = {}
    for d in os.listdir(ROOT):
        p = os.path.join(ROOT, d)
        if os.path.isdir(p) and d not in styles:
            for k, v in refs_in(p).items():
                shared.setdefault(k, set()).update(v)
    defs, own, body = {}, {}, {}
    for s in styles:
        t = read(os.path.join(ROOT, s, "theme.dil"))
        body[s] = t
        defs[s] = set(DEF.findall(t)) | set(FUN.findall(t))
        own[s] = refs_in(os.path.join(ROOT, s))
        # ...and what the art of the styles it stands on reads (base.txt): that
        # art is drawn with this style's Theme. (A file this style has of its
        # own hides the base's of the same name.)
        chain = [s]
        for at in chain:
            b = os.path.join(ROOT, at, "base.txt")
            base = open(b).read().split()[:1] if os.path.exists(b) else []
            if base and base[0] not in chain and len(chain) < 8:
                chain.append(base[0])
        mine = set(os.listdir(os.path.join(ROOT, s)))
        for at in chain[1:]:
            for k, v in refs_in(os.path.join(ROOT, at)).items():
                v = {fn for fn in v if fn not in mine}
                if v:
                    own[s].setdefault(k, set()).update(v)

    print("== read by a control, not defined by the style")
    for s in styles:
        need = dict(shared)
        for k, v in own[s].items():
            need.setdefault(k, set()).update(v)
        missing = sorted(k for k in need if k not in defs[s])
        for k in missing:
            print("  %-12s %-34s %s" % (s, k, ", ".join(sorted(need[k]))[:90]))
    print()
    print("== defined by some styles only")
    allnames = set().union(*defs.values())
    for k in sorted(allnames):
        have = [s for s in styles if k in defs[s]]
        if len(have) != len(styles):
            print("  %-34s %s" % (k, " ".join(have) if len(have) <= len(styles) // 2
                                  else "all but " + " ".join(s for s in styles if s not in have)))
    if DEAD:
        print()
        print("== defined, read by nothing in dil/controls")
        for s in styles:
            used = set(shared) | set(own[s])
            for k in sorted(defs[s]):
                if k in used:
                    continue
                # read by the theme's own right-hand sides?
                if len(re.findall(r"\b%s\b" % re.escape(k), body[s])) > 1:
                    continue
                print("  %-12s %s" % (s, k))


if __name__ == "__main__":
    main()
