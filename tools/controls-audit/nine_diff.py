"""Ninth audit: the styles' probe lines side by side, only where they disagree.

    python tools/controls-audit/nine_diff.py contract|pointer|closed [--all]
    python tools/controls-audit/nine_diff.py accent|cost

Reads build/controls-audit-shots/nine/<probe>-<style>.txt (run-nine.ps1). A
line is keyed by its label (the text up to the first colon, with how many
times that label came before it); styles that print the same rest are grouped.
`accent` prints a table instead: per control, the pink counted under the
accent in each style.
"""
import re
import sys
from collections import OrderedDict
from pathlib import Path

STYLES = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']
ROOT = Path(__file__).resolve().parents[2] / 'build' / 'controls-audit-shots' / 'nine'


def lines(probe, style):
    f = ROOT / f'{probe}-{style}.txt'
    if not f.exists():
        return []
    return [l.rstrip() for l in f.read_text(encoding='utf-8', errors='replace').splitlines() if l.startswith('PROBE')]


def keyed(ls):
    seen = {}
    out = OrderedDict()
    for l in ls:
        body = l[6:]
        m = re.match(r'(\s*[^:]*:)(.*)$', body)
        label, rest = (m.group(1).strip(), m.group(2).strip()) if m else (body, '')
        n = seen.get(label, 0)
        seen[label] = n + 1
        out[(label, n)] = re.sub(r'\s+', ' ', rest)
    return out


def diff(probe, show_all):
    per = {s: keyed(lines(probe, s)) for s in STYLES}
    keys = []
    for s in STYLES:
        for k in per[s]:
            if k not in keys:
                keys.append(k)
    same = 0
    for k in keys:
        groups = OrderedDict()
        for s in STYLES:
            groups.setdefault(per[s].get(k, '<no line>'), []).append(s)
        if len(groups) == 1 and not show_all:
            same += 1
            continue
        print(k[0])
        for rest, who in groups.items():
            print(f'    {",".join(who) if len(who) < len(STYLES) else "all"}:  {rest}')
    print(f'\n{same} lines the same in every style, {len(keys) - same} differing')


def accent():
    rows = OrderedDict()
    for s in STYLES:
        for l in lines('accent', s):
            m = re.match(r'PROBE (pink|then orange)\s+(\w+)\s+plain: coloured\s+(\d+), this hue\s+(\d+) \| under the accent: '
                         r'coloured\s+(\d+), this hue\s+(\d+)', l)
            if m:
                rows.setdefault((m.group(1), m.group(2)), {})[s] = (int(m.group(3)), int(m.group(5)), int(m.group(6)))
    print('how much of the accent written on the container shows (pixels of that hue) / coloured pixels the control has at all')
    print(f'{"":22}' + ''.join(f'{s:>13}' for s in STYLES))
    for (when, name), by in rows.items():
        print(f'{when:12}{name:10}' + ''.join(f'{(str(by[s][2]) + "/" + str(by[s][1])) if s in by else "-":>13}' for s in STYLES))
    for s in STYLES:
        for l in lines('accent', s):
            if 'dialog' in l or 'menu item' in l or 'left anywhere' in l:
                print(f'{s:12} {l[6:]}')


def cost():
    rows = OrderedDict()
    for s in STYLES:
        for l in lines('cost', s):
            m = re.match(r'PROBE (\w+)\s+build\s+([\d.]+) ms each\s+frame with 30 at rest\s+([\d.]+) us\s+take away\s+([\d.]+)', l)
            if m:
                rows.setdefault(m.group(1), {})[s] = (float(m.group(2)), float(m.group(3)))
    for title, i, fmt in (('building one, microseconds', 0, lambda v: f'{v * 1000:.0f}'),
                          ('one frame with thirty at rest, microseconds', 1, lambda v: f'{v:.0f}')):
        print(title)
        print(f'{"":16}' + ''.join(f'{s:>12}' for s in STYLES))
        for name, by in rows.items():
            print(f'{name:16}' + ''.join(f'{fmt(by[s][i]) if s in by else "-":>12}' for s in STYLES))
        print()


if __name__ == '__main__':
    what = sys.argv[1] if len(sys.argv) > 1 else 'contract'
    if what == 'accent':
        accent()
    elif what == 'cost':
        cost()
    else:
        diff(what, '--all' in sys.argv)
