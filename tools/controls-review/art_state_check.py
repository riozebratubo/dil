#!/usr/bin/env python3
"""Lists, for every style's artwork file, the properties it declares and never
reads: a state a control hands in (focused, hovered, pressed, active, ...)
that the style's art does not draw.

Run from anywhere:  python tools/controls-review/art_state_check.py [path/to/dil/controls]

It also prints, per artwork component, which styles ship their own file and
which fall back to common's -- and the properties one style's art declares
that another's does not (a control that passes it would not compile there).
Text only: it does not parse DIL, so a property read through a longer
expression on another line is still found, and one named only in a comment
is not counted as read.
"""

import glob
import os
import re
import sys

DECL = re.compile(r'^\s*(?:readonly\s+)?property\s+[\w<>, ]+?\s+([\w.]+)\s*:', re.M)
ROOT_ID = re.compile(r'^\s*id:\s*(\w+)', re.M)


def strip_comments(text):
    return re.sub(r'//[^\n]*', '', text)


def read(path):
    with open(path, encoding='utf-8-sig') as f:
        return f.read()


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, '..', '..', 'dil', 'controls')
    root = os.path.abspath(root)
    styles = sorted(os.path.basename(os.path.dirname(p)) for p in glob.glob(os.path.join(root, '*', 'theme.dil')))
    art = {}       # file name -> {style: set(declared)}
    for s in styles + ['common']:
        for path in glob.glob(os.path.join(root, s, '*.dil')):
            name = os.path.basename(path)
            if name == 'theme.dil':
                continue
            if s == 'common' and not any(os.path.exists(os.path.join(root, t, name)) for t in styles):
                continue
            text = strip_comments(read(path))
            decl = [d for d in DECL.findall(text)]
            m = ROOT_ID.search(text)
            rid = m.group(1) if m else ''
            unread = []
            for d in decl:
                key = d.replace('.', '_')
                # read as `id.name`, or bare `name` somewhere other than its own declaration
                uses = len(re.findall(r'\b%s\.%s\b' % (re.escape(rid), re.escape(key)), text)) if rid else 0
                uses += len(re.findall(r'(?<![\w.])%s\b(?!\s*:)' % re.escape(key), text)) - 0
                # the declaration itself matches the bare form once when not followed by ':' -- it is, so 0
                if uses == 0:
                    unread.append(d)
            art.setdefault(name, {})[s] = (set(decl), unread)

    for name in sorted(art):
        have = art[name]
        own = [s for s in styles if s in have]
        print('== %s: own in %s%s' % (name, ', '.join(own) or '-',
                                      '' if len(own) == len(styles) else
                                      ' | common for ' + ', '.join(s for s in styles if s not in have)))
        for s in sorted(have):
            if have[s][1]:
                print('   %-12s never reads: %s' % (s, ', '.join(have[s][1])))
        allp = set()
        for s in have:
            allp |= {p for p in have[s][0] if not p.startswith('dil_')}
        # inputs: declared by at least half of them
        for p in sorted(allp):
            lack = [s for s in sorted(have) if p not in have[s][0]]
            if lack and len(lack) <= len(have) / 2:
                print('   %-12s declared by most, not by: %s' % (p, ', '.join(lack)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
