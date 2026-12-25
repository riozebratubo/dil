#!/usr/bin/env python3
"""Checks the Theme tokens of dil/controls.

Run from anywhere:  python tools/theme_token_check.py [path/to/dil/controls]

Reports, for the styles found (every folder with a theme.dil):
  - a Theme.<token> read by a common control (or tray/audio/nav) that some
    style's theme.dil does not declare;
  - a Theme.<token> read by a style's own artwork that its theme.dil lacks;
  - tokens a theme declares that nothing under dil/controls reads (most are
    there for apps; the list is for spotting stale ones);
  - artwork files that are byte-identical between two styles.
"""

import glob
import os
import re
import sys

DECL = re.compile(r'^\s*(?:readonly\s+)?property\s+\w+(?:<[^>]+>)?\s+([\w.]+)\s*:', re.M)
FUNC = re.compile(r'^\s*function\s+(\w+)\s*\(', re.M)
USE = re.compile(r'\bTheme\.(\w+)')


def strip_comments(text):
    return re.sub(r'//[^\n]*', '', text)


def read(path):
    with open(path, encoding='utf-8') as f:
        return f.read()


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, '..', 'dil', 'controls')
    root = os.path.abspath(root)
    themes = sorted(os.path.basename(os.path.dirname(p)) for p in glob.glob(os.path.join(root, '*', 'theme.dil')))
    if not themes:
        print('no theme.dil under', root)
        return 1

    declared = {}
    for t in themes:
        text = read(os.path.join(root, t, 'theme.dil'))
        declared[t] = set(DECL.findall(text)) | set(FUNC.findall(text))

    problems = 0
    used = {}
    shared = [d for d in ('common', 'tray', 'audio', 'nav', 'inbound') if os.path.isdir(os.path.join(root, d))]
    for d in shared:
        for path in glob.glob(os.path.join(root, d, '*.dil')):
            for name in USE.findall(strip_comments(read(path))):
                used.setdefault(name, set()).add(os.path.basename(path))
    for name in sorted(used):
        missing = [t for t in themes if name not in declared[t]]
        if missing:
            problems += 1
            print('MISSING  Theme.%s (read by %s) is not in: %s' % (name, ', '.join(sorted(used[name])), ', '.join(missing)))

    every_use = set(used)
    for t in themes:
        for path in glob.glob(os.path.join(root, t, '*.dil')):
            for name in USE.findall(strip_comments(read(path))):
                every_use.add(name)
                if name not in declared[t]:
                    problems += 1
                    print('MISSING  %s/%s reads Theme.%s, which %s/theme.dil lacks' % (t, os.path.basename(path), name, t))

    for t in themes:
        text = strip_comments(read(os.path.join(root, t, 'theme.dil')))
        unused = []
        for name in sorted(declared[t]):
            if name in every_use:
                continue
            if len(re.findall(r'(?<![\w.])' + re.escape(name) + r'(?!\w)', text)) <= 1:
                unused.append(name)
        print('UNUSED   %s: %d token(s) nothing in controls reads: %s' % (t, len(unused), ', '.join(unused)))

    for i, a in enumerate(themes):
        for b in themes[i + 1:]:
            same = []
            for path in glob.glob(os.path.join(root, a, '*.dil')):
                other = os.path.join(root, b, os.path.basename(path))
                if os.path.basename(path) != 'theme.dil' and os.path.isfile(other) and read(path) == read(other):
                    same.append(os.path.basename(path))
            if same:
                print('SAME     %s and %s share %d identical file(s): %s' % (a, b, len(same), ', '.join(sorted(same))))

    print('%d style(s), %d missing-token problem(s)' % (len(themes), problems))
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
