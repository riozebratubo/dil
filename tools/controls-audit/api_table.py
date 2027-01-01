#!/usr/bin/env python3
"""The public face of every control in dil/controls/common, for reading side
by side: its base, and the properties, callbacks (and signals) and functions it declares
itself (names starting with dil_ left out).

    python api_table.py             one block a control
    python api_table.py --names     every name, with the controls that declare it
    python api_table.py --types     names declared with more than one type or default

Only the component's own body is read (depth 1 inside its braces), so a
property of an inner element does not show.
"""
import os
import re
import sys
from collections import defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
COMMON = os.path.normpath(os.path.join(HERE, '..', '..', 'dil', 'controls', 'common'))

HEAD = re.compile(r'^(?:global\s+)?([A-Z]\w*)\s*:\s*([A-Z]\w*)\s*\{')
PROP = re.compile(r'^\s*(readonly\s+)?property\s+([\w.<>\[\]]+)\s+([\w.]+)\s*(?::\s*(.*))?$')
CALL = re.compile(r'^\s*(?:callback|signal)\s+(\w+)\s*\(([^)]*)\)')
FUNC = re.compile(r'^\s*function\s+(\w+)\s*\(([^)]*)\)')


def strip(line):
    out, q = [], None
    i = 0
    while i < len(line):
        c = line[i]
        if q:
            if c == '\\':
                i += 2
                continue
            if c == q:
                q = None
        elif c in '"\'':
            q = c
        elif c == '/' and line[i:i + 2] == '//':
            break
        out.append(c)
        i += 1
    return ''.join(out)


def read(path):
    comps = []
    cur, depth, native = None, 0, False
    for raw in open(path, encoding='utf-8'):
        line = strip(raw.rstrip('\r\n'))
        if cur is None:
            m = HEAD.match(line)
            if m:
                cur = {'name': m.group(1), 'base': m.group(2), 'props': [], 'calls': [], 'funcs': []}
                comps.append(cur)
                depth = line.count('{') - line.count('}')
                if depth <= 0:
                    cur = None
            continue
        if depth == 1:
            m = PROP.match(line)
            if m and not m.group(3).startswith('dil_'):
                cur['props'].append((m.group(3), m.group(2), bool(m.group(1)), (m.group(4) or '').strip()))
            m = CALL.match(line)
            if m and not m.group(1).startswith('dil_'):
                cur['calls'].append((m.group(1), m.group(2).strip()))
            m = FUNC.match(line)
            if m and not m.group(1).startswith('dil_'):
                cur['funcs'].append((m.group(1), m.group(2).strip()))
        depth += line.count('{') - line.count('}')
        if depth <= 0:
            cur = None
    return comps


def main():
    allc = []
    for f in sorted(os.listdir(COMMON)):
        if f.endswith('.dil'):
            for c in read(os.path.join(COMMON, f)):
                c['file'] = f
                allc.append(c)
    mode = sys.argv[1] if len(sys.argv) > 1 else ''
    if mode == '--names':
        props, calls, funcs = defaultdict(list), defaultdict(list), defaultdict(list)
        for c in allc:
            for p in c['props']:
                props[p[0]].append(c['name'])
            for p in c['calls']:
                calls[p[0]].append(c['name'])
            for p in c['funcs']:
                funcs[p[0]].append(c['name'])
        for title, d in (('PROPERTIES', props), ('CALLBACKS', calls), ('FUNCTIONS', funcs)):
            print('== ' + title)
            for k in sorted(d):
                print('  %-28s %s' % (k, ' '.join(d[k])))
        return
    if mode == '--types':
        seen = defaultdict(lambda: defaultdict(list))
        for c in allc:
            for name, typ, ro, dflt in c['props']:
                seen[name][typ].append(c['name'])
        for name in sorted(seen):
            if len(seen[name]) > 1:
                print(name)
                for typ, who in seen[name].items():
                    print('    %-10s %s' % (typ, ' '.join(who)))
        print()
        sig = defaultdict(lambda: defaultdict(list))
        for c in allc:
            for name, args in c['calls']:
                sig[name][args].append(c['name'])
        for name in sorted(sig):
            if len(sig[name]) > 1:
                print('callback ' + name)
                for args, who in sig[name].items():
                    print('    (%s)  %s' % (args, ' '.join(who)))
        return
    for c in allc:
        print('%s : %s   (%s)' % (c['name'], c['base'], c['file']))
        if c['props']:
            print('  props: ' + ', '.join(('~' if p[2] else '') + p[0] for p in c['props']))
        if c['calls']:
            print('  calls: ' + ', '.join('%s(%s)' % p for p in c['calls']))
        if c['funcs']:
            print('  funcs: ' + ', '.join('%s(%s)' % p for p in c['funcs']))


if __name__ == '__main__':
    main()
