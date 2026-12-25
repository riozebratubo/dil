# Compare the properties each style's art component declares with what the
# common controls set on an instance of it (pass 6, 2026-10-07).
import os, re, sys
root = sys.argv[1]
ctl = os.path.join(root, 'dil', 'controls')
styles = ['material', 'materialyou', 'material2', 'fluent', 'cupertino', 'simple', 'neu']
def comp_props(path):
    s = open(path, encoding='utf-8').read()
    return set(re.findall(r'^\s*(?:readonly\s+)?property\s+\w+(?:<\w+>)?\s+([\w.]+)', s, re.M)), s
arts = {}
for st in styles + ['common']:
    for f in os.listdir(os.path.join(ctl, st)):
        if f.endswith('.dil'):
            props, s = comp_props(os.path.join(ctl, st, f))
            m = re.search(r'^(\w+)\s*:\s*\w+\s*\{', s, re.M)
            if m:
                arts.setdefault(m.group(1), {})[st] = props
# uses: instances of art components in common/*.dil and the props set on them
uses = {}
for f in os.listdir(os.path.join(ctl, 'common')):
    s = open(os.path.join(ctl, 'common', f), encoding='utf-8').read()
    for name in arts:
        for m in re.finditer(r'\b' + name + r'\s*\{', s):
            # balanced block
            i = m.end(); depth = 1; j = i
            while depth and j < len(s):
                if s[j] == '{': depth += 1
                elif s[j] == '}': depth -= 1
                j += 1
            body = s[i:j-1]
            # only top-level assignments
            d = 0; top = []
            for line in body.split('\n'):
                if d == 0:
                    mm = re.match(r'\s*([\w.]+)\s*:', line)
                    if mm: top.append(mm.group(1))
                d += line.count('{') - line.count('}')
            for p in top:
                uses.setdefault(name, set()).add((p, f))
base = {'anchors.fill','anchors.centerIn','id','width','height','x','y','visible','anchors.margins','opacity','z'}
for name, us in sorted(uses.items()):
    for st in styles:
        have = arts[name].get(st) or arts[name].get('common')
        if have is None:
            print(f'{name}: no art in {st} nor common'); continue
        for p, f in sorted(us):
            if p in base or p.startswith('anchors.'): continue
            if p not in have:
                print(f'{name} [{st}]: {f} sets "{p}" which is not declared')
