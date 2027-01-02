# The eighth audit's probe outputs, one style beside another.
#
#     python tools/controls-audit/eight_tables.py align   # heights, text middles, insets, sizes
#     python tools/controls-audit/eight_tables.py rest    # frames until the screen rests, per step
#     python tools/controls-audit/eight_tables.py diff scroll|text   # lines that differ from material's
#
# Reads build/controls-audit-shots/eight/<probe>-<style>.txt (probes/run-eight.ps1 writes them).
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
OUT = os.path.join(ROOT, 'build', 'controls-audit-shots', 'eight')
ALL = ['simple', 'material', 'material2', 'materialp', 'materialyou', 'fluent', 'cupertino', 'neu']


def lines(probe, style):
    p = os.path.join(OUT, f'{probe}-{style}.txt')
    if not os.path.exists(p):
        return []
    return [l.rstrip('\n') for l in open(p, encoding='utf-8', errors='replace') if l.startswith('PROBE')]


def align():
    rows = {}
    order = []
    for st in ALL:
        second = False
        for l in lines('align', st):
            if l.strip() == 'PROBE --':
                second = True
                continue
            m = re.match(r'PROBE (\S+)\s+h=\s*([\d.]+) w=\s*([\d.]+) offMid=\s*([-+\d.]+)\s+text: h=\s*([\d.]+) mid=\s*([-+\d.]+) '
                         r'left=\s*([-\d.]+) px=(\S*)', l)
            if not m:
                continue
            key = ('2:' if second else '1:') + m.group(1)
            if key not in rows:
                rows[key] = {}
                order.append(key)
            rows[key][st] = m.groups()[1:]
    for title, idx in (('control height', 0), ('text middle against the row middle', 4), ('text inset from the left edge', 5),
                       ('text box height (its size)', 3), ('pixelSize', 6)):
        print(f'== {title}')
        print(f'{"":14}' + ''.join(f'{st[:10]:>11}' for st in ALL))
        for k in order:
            print(f'{k:14}' + ''.join(f'{rows[k].get(st, ("?",) * 7)[idx]:>11}' for st in ALL))
        print()


def rest():
    table = {}
    order = []
    for st in ALL:
        head = ''
        seen = {}
        for l in lines('rest', st):
            m = re.match(r'PROBE (.*?)\s+(NEVER at rest|\d+ frames,\s*\d+ ms)$', l)
            if not m:
                continue
            what = m.group(1)
            if not what.startswith(' '):
                head = what
                key = what
            else:
                key = head + ' /' + what
            seen[key] = seen.get(key, 0) + 1
            if seen[key] > 1:
                key += f' #{seen[key]}'
            val = 'never' if 'NEVER' in m.group(2) else m.group(2).split(' ')[0]
            if key not in table:
                table[key] = {}
                order.append(key)
            table[key][st] = val
    print(f'{"frames until rest":62}' + ''.join(f'{st[:9]:>10}' for st in ALL))
    for k in order:
        print(f'{k[:62]:62}' + ''.join(f'{table[k].get(st, "?"):>10}' for st in ALL))


def diff(probe):
    base = lines(probe, 'material')
    for st in ALL:
        if st == 'material':
            continue
        other = lines(probe, st)
        print(f'--- {st}')
        for a, b in zip(base, other):
            if a != b:
                print('  material: ' + a[6:])
                print(f'  {st:>8}: ' + b[6:])
        if len(base) != len(other):
            print(f'  {len(base)} lines against {len(other)}')


if __name__ == '__main__':
    what = sys.argv[1] if len(sys.argv) > 1 else 'align'
    if what == 'align':
        align()
    elif what == 'rest':
        rest()
    else:
        diff(sys.argv[2])
