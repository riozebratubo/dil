"""Theme tokens side by side across the styles.

    python tools/controls-audit/theme_compare.py            numbers that differ between styles
    python tools/controls-audit/theme_compare.py --fixed    colour tokens one literal in light and dark
    python tools/controls-audit/theme_compare.py --all      every token, as written
    python tools/controls-audit/theme_compare.py word       tokens whose name contains the word

A style standing on another (base.txt) shows the base's value where it writes
none of its own.
"""
import os
import re
import sys

ROOT = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..', 'dil', 'controls'))
STYLES = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']
PROP = re.compile(r'^\s*(?:readonly\s+)?property\s+(\w+)\s+(\w+)\s*:\s*(.*)$')


def tokens(style):
    out = {}
    path = os.path.join(ROOT, style, 'theme.dil')
    with open(path, encoding='utf-8', errors='replace') as f:
        lines = f.read().split('\n')
    i = 0
    while i < len(lines):
        m = PROP.match(lines[i])
        if m:
            kind, name, value = m.groups()
            value = re.sub(r'\s*//.*$', '', value).strip()
            # a value carried over the next lines
            while i + 1 < len(lines) and (value.endswith(('?', ':', '(', ',', '+', '-', '*', '||', '&&'))
                                          or re.match(r'^\s*[:?]', lines[i + 1])):
                i += 1
                value += ' ' + re.sub(r'\s*//.*$', '', lines[i]).strip()
            out[name] = (kind, re.sub(r'\s+', ' ', value))
        i += 1
    return out


def main():
    args = sys.argv[1:]
    per = {s: tokens(s) for s in STYLES}
    names = sorted(set().union(*[set(t) for t in per.values()]))
    mode = args[0] if args else ''
    for name in names:
        kinds = {per[s][name][0] for s in STYLES if name in per[s]}
        vals = [per[s].get(name, ('', '-'))[1] for s in STYLES]
        if mode == '--fixed':
            if 'color' not in kinds:
                continue
            fixed = [s for s in STYLES if name in per[s] and re.fullmatch(r'"#[0-9a-fA-F]+"', per[s][name][1])
                     and not per[s][name][1].lower().startswith('"#00000000')]
            if fixed:
                print(f'{name:38}' + '  '.join(f'{s}={per[s][name][1]}' for s in fixed))
            continue
        if mode == '--all' or (mode and not mode.startswith('--') and mode.lower() in name.lower()):
            print(name)
            for s in STYLES:
                print(f'    {s:12}{per[s].get(name, ("", "-"))[1]}')
            continue
        if mode:
            continue
        if not kinds & {'real', 'int', 'bool'}:
            continue
        present = [v for v in vals if v != '-']
        if len(set(present)) <= 1:
            continue
        if all(len(v) <= 14 for v in vals):
            print(f'{name:36}' + ''.join(f'{v:>14}' for v in vals))
        else:
            print(name)
            for s in STYLES:
                print(f'    {s:12}{per[s].get(name, ("", "-"))[1]}')
    if not mode:
        print(' ' * 36 + ''.join(f'{s:>14}' for s in STYLES))


if __name__ == '__main__':
    main()
