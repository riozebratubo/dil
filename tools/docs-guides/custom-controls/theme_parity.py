"""Compare the Theme globals of every DIL style.

Each style's dil/controls/<style>/theme.dil declares `global Theme`. The
reference says they declare the same properties, so a screen that reads Theme
compiles under every style. This lists, for each property name that is not in
every style, which styles have it -- and, for the properties the reference
calls "set" (dark, accentLight, ...), whether each style declares them as plain
values (assignable) or computed from others (not assignable).

    python tools/docs-guides/custom-controls/theme_parity.py [--all]

--all also prints the properties every style has, with their kind per style.
Written for docs/CUSTOM_CONTROLS_AND_STYLES.md (2026-10-19).
"""
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
CONTROLS = os.path.join(ROOT, "dil", "controls")
STYLES = ["material", "simple", "material2", "fluent", "cupertino", "materialyou", "neu"]
SETTINGS = ["dark", "followSystemDark", "desktopScale", "accentLight", "accentDark",
            "onAccentLight", "onAccentDark", "primaryColor", "accentColor",
            "customPrimary", "customAccent", "seedColor"]

DECL = re.compile(r"^\s*(readonly\s+)?property\s+(\w+(?:<[^>]*>)?)\s+(\w+)\s*(:\s*(.*))?$")
LITERAL = re.compile(r"^(-?[0-9.]+|true|false|\"[^\"]*\")\s*(//.*)?$")


def read(style):
    path = os.path.join(CONTROLS, style, "theme.dil")
    props = {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            m = DECL.match(line)
            if not m:
                continue
            ro, typ, name, _, value = m.groups()
            value = (value or "").strip()
            if ro:
                kind = "readonly"
            elif value == "" or LITERAL.match(value):
                kind = "plain"
            else:
                kind = "computed"
            props[name] = (typ, kind)
    return props


def main():
    show_all = "--all" in sys.argv
    themes = {s: read(s) for s in STYLES}
    names = sorted(set().union(*[set(t) for t in themes.values()]))
    print("properties per style: " + ", ".join(f"{s} {len(themes[s])}" for s in STYLES))
    print()
    print("the settings the reference lists, per style (plain = assignable):")
    for n in SETTINGS:
        row = []
        for s in STYLES:
            p = themes[s].get(n)
            row.append(f"{s}={p[1] if p else 'MISSING'}")
        print(f"  {n:18} " + "  ".join(row))
    print()
    partial = [n for n in names if not all(n in themes[s] for s in STYLES)]
    print(f"{len(partial)} properties not in every style:")
    for n in partial:
        have = [s for s in STYLES if n in themes[s]]
        print(f"  {n:34} only in {', '.join(have)}")
    if show_all:
        print()
        for n in names:
            if n in partial:
                continue
            print(f"  {n:34} " + " ".join(themes[s][n][1][0] for s in STYLES))


if __name__ == "__main__":
    main()
