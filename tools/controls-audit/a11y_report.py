"""Reads the accessibility trees audit_seven.cpp wrote (a11y-<page>.txt in
build/controls-audit-shots/<style>/) and reports what a screen reader would
trip over.

  python a11y_report.py            every check, all styles
  python a11y_report.py --targets  only the table of small targets
  python a11y_report.py --diff     only where styles' trees differ

Checks:
  OFFSCREEN  a node wholly outside the page (a closed drawer's rows)
  TWICE      a child that says its parent's name again, or the same text
  NONAME     a Dialog, or something clickable/adjustable, with neither a
             name nor a description
  EMPTYBOX   a node with no width or height
  targets    clickable or adjustable nodes under 48 dp (and under 32) in
             either direction, per style
  diff       pages whose list of role/name/description/flags is not the same
             in every style (the controls are shared: it should be)
"""
import os
import sys
from collections import defaultdict

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'build', 'controls-audit-shots')
STYLES = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']
SIZES = {'x-nav': (412, 520), 'x-loading': (412, 420), 'x-sheet': (412, 520), 'n-suite-bar': (412, 520),
         'n-suite-rail': (700, 520), 'n-editbar': (412, 260), 'n-editbar-edit': (412, 260), 'n-pull': (412, 420),
         'n-color': (412, 520), 's-focus': (1160, 1500), 's-new': (1000, 760)}


def size_of(page):
    if page in SIZES:
        return SIZES[page]
    if page.startswith('n-pick-'):
        return (412, 760)
    if page.startswith('s-short-'):
        return (740, 360)
    return (412, 900)


def load(style):
    pages = {}
    d = os.path.join(ROOT, style)
    if not os.path.isdir(d):
        return pages
    for f in sorted(os.listdir(d)):
        if not (f.startswith('a11y-') and f.endswith('.txt')):
            continue
        nodes = []
        stack = []
        for line in open(os.path.join(d, f), encoding='utf-8', errors='replace'):
            line = line.rstrip('\n')
            if not line.strip():
                continue
            depth = (len(line) - len(line.lstrip(' '))) // 2
            parts = [p.strip() for p in line.split('|')]
            if len(parts) < 5:
                continue
            x, y, w, h = [float(v) for v in parts[4].split(',')]
            n = dict(role=parts[0], name=parts[1], desc=parts[2], flags=parts[3], x=x, y=y, w=w, h=h,
                     depth=depth, parent=None)
            stack = stack[:depth]
            if stack:
                n['parent'] = stack[-1]
            stack.append(n)
            nodes.append(n)
        pages[f[5:-4]] = nodes
    return pages


def main():
    only = sys.argv[1] if len(sys.argv) > 1 else ''
    data = {s: load(s) for s in STYLES}
    data = {s: p for s, p in data.items() if p}
    if not data:
        print('no trees under', ROOT)
        return

    if only in ('', '--checks'):
        seen = defaultdict(set)   # (check, page, text) -> styles
        for style, pages in data.items():
            for page, nodes in pages.items():
                sw, sh = size_of(page)
                for n in nodes:
                    what = '%s "%s"' % (n['role'], n['name'] or n['desc'])
                    if n['x'] + n['w'] <= 0 or n['y'] + n['h'] <= 0 or n['x'] >= sw or n['y'] >= sh:
                        seen[('OFFSCREEN', page, what)].add(style)
                    elif n['w'] <= 0 or n['h'] <= 0:
                        seen[('EMPTYBOX', page, what)].add(style)
                    p = n['parent']
                    if p and n['name'] and (n['name'] == p['name'] or n['name'] == p['desc']):
                        seen[('TWICE', page, '%s in %s "%s"' % (n['role'], p['role'], n['name']))].add(style)
                    act = 'c' in n['flags'] or 'a' in n['flags'] or n['role'] == 'Dialog'
                    if act and not n['name'] and not n['desc']:
                        seen[('NONAME', page, '%s at %d,%d %dx%d' % (n['role'], n['x'], n['y'], n['w'], n['h']))].add(style)
        # Fold: the same check and text on many pages is one line.
        fold = defaultdict(lambda: [set(), set()])
        for (check, page, what), styles in seen.items():
            key = (check, what if check != 'NONAME' else what.split(' at ')[0])
            fold[key][0].add(page)
            fold[key][1] |= styles
        for (check, what), (pages, styles) in sorted(fold.items()):
            st = 'all' if len(styles) == len(data) else ','.join(sorted(styles))
            pg = sorted(pages)
            print('%-9s %-58s %s  [%s%s]' % (check, what[:58], st, ', '.join(pg[:4]), ', ...' if len(pg) > 4 else ''))

    if only in ('', '--targets'):
        print()
        print('Clickable or adjustable nodes under 48 dp (smaller side), by role and name: the size in each style')
        rows = defaultdict(dict)
        for style, pages in data.items():
            for page, nodes in pages.items():
                sw, sh = size_of(page)
                idx = defaultdict(int)
                for n in nodes:
                    if not ('c' in n['flags'] or 'a' in n['flags']):
                        continue
                    if n['x'] + n['w'] <= 0 or n['x'] >= sw or n['y'] + n['h'] > sh:   # off the page, or cut by its edge
                        continue
                    key0 = (page, n['role'], n['name'] or n['desc'])
                    idx[key0] += 1
                    rows[key0 + (idx[key0],)][style] = (n['w'], n['h'])
        print('%-16s %-34s %s' % ('page', 'node', ' '.join('%-9s' % s[:9] for s in data)))
        shown = set()
        for key, per in sorted(rows.items()):
            if min(min(v) for v in per.values()) >= 48:
                continue
            sig = (key[1], key[2], tuple(sorted(per.items())))
            if sig in shown or key[2].endswith(', 2026'):
                continue
            shown.add(sig)
            cells = []
            for s in data:
                v = per.get(s)
                cells.append('%-9s' % ('-' if not v else '%dx%d%s' % (v[0], v[1], '!' if min(v) < 32 else '')))
            print('%-16s %-34s %s' % (key[0][:16], ('%s %s' % (key[1], key[2]))[:34], ' '.join(cells)))

    if only in ('', '--diff'):
        print()
        print('Pages whose nodes (role, name, description, flags) differ between styles')
        base = 'material' if 'material' in data else next(iter(data))
        for page in sorted(data[base]):
            ref = [(n['role'], n['name'], n['desc'], n['flags']) for n in data[base][page]]
            for style, pages in data.items():
                if style == base or page not in pages:
                    continue
                got = [(n['role'], n['name'], n['desc'], n['flags']) for n in pages[page]]
                if got != ref:
                    a = [g for g in got if g not in ref]
                    b = [r for r in ref if r not in got]
                    print('  %-16s %-12s %d nodes (material %d)' % (page, style, len(got), len(ref)))
                    for g in a[:4]:
                        print('      only %s: %s' % (style, ' | '.join(g)))
                    for r in b[:4]:
                        print('      only %s: %s' % (base, ' | '.join(r)))


if __name__ == '__main__':
    main()
