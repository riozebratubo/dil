"""Expand a DIL component's by-value member tree (from DWARF) and count what it holds.

Usage: python -I dwarf_tree_count.py <libmain.so> <RootClass> [--top 30]

Each ui::<X> member is expanded recursively (dilc emits children by value), so the
counts are the number of instances of every type that live inside one RootClass,
and "bytes" is count * sizeof. dil:: primitives (Item, Text, MouseArea, ...) are
leaves. One llvm-dwarfdump call per distinct ui:: type, cached.
"""
import argparse, os, re, subprocess
from collections import Counter, defaultdict

DD = os.path.expandvars(r'%LOCALAPPDATA%\Android\Sdk\ndk\27.0.12077973\toolchains\llvm'
                        r'\prebuilt\windows-x86_64\bin\llvm-dwarfdump.exe')
HDR = re.compile(r'^0x[0-9a-f]+:(\s+)(DW_TAG_\w+)')
cache = {}


def layout(lib, name):
    """-> (byte_size, [(member type name, member size)]) for the biggest definition of name."""
    if name in cache:
        return cache[name]
    out = subprocess.run([DD, '--name=' + name, '--show-children', '-c', lib],
                         capture_output=True, text=True).stdout.split('\n')
    defs, cur = [], None
    for l in out:
        m = HDR.match(l)
        if m and len(m.group(1)) == 1 and m.group(2) in ('DW_TAG_class_type', 'DW_TAG_structure_type'):
            cur = [l]; defs.append(cur)
        elif cur is not None:
            cur.append(l)

    def size_of(d):
        for l in d[:12]:
            m = re.search(r'DW_AT_byte_size\s+\((0x[0-9a-f]+)\)', l)
            if m: return int(m.group(1), 16)
        return 0
    if not defs:
        cache[name] = (0, []); return cache[name]
    d = max(defs, key=size_of); total = size_of(d)
    ind = None; items = []; it = None
    for l in d[1:]:
        m = HDR.match(l)
        if m:
            if ind is None: ind = len(m.group(1))
            it = None
            if len(m.group(1)) == ind and m.group(2) == 'DW_TAG_member':
                it = {}; items.append(it)
            continue
        if it is None: continue
        m = re.search(r'DW_AT_type\s+\(0x[0-9a-f]+ "(.*)"\)', l)
        if m: it['type'] = m.group(1)
        m = re.search(r'DW_AT_data_member_location\s+\((0x[0-9a-f]+)\)', l)
        if m: it['off'] = int(m.group(1), 16)
    items = sorted([i for i in items if 'off' in i and 'type' in i], key=lambda i: i['off'])
    res = []
    for a, b in zip(items, items[1:] + [{'off': total}]):
        res.append((a['type'], b['off'] - a['off']))
    cache[name] = (total, res)
    return cache[name]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('lib'); ap.add_argument('root')
    ap.add_argument('--top', type=int, default=30)
    args = ap.parse_args()
    counts = Counter(); sizes = {}

    def walk(tname, mult):
        short = tname.split('::')[-1]
        total, mem = layout(args.lib, short)
        for mt, ms in mem:
            if mt.startswith('ui::'):
                counts[mt] += mult; sizes[mt] = ms
                walk(mt, mult)
            elif mt.startswith('dil::') and ms >= 48:
                counts[mt] += mult; sizes[mt] = max(sizes.get(mt, 0), ms)
    total, _ = layout(args.lib, args.root)
    walk(args.root, 1)
    print('%s: %d bytes' % (args.root, total))
    print('\n== ui:: components inside (count, sizeof, count*sizeof incl. children) ==')
    for t, c in sorted([(t, c) for t, c in counts.items() if t.startswith('ui::')],
                       key=lambda tc: -tc[1] * sizes[tc[0]])[:args.top]:
        print('  %5d x %8d = %9d  %s' % (c, sizes[t], c * sizes[t], t))
    print('\n== dil:: primitives inside (count, member slot size) ==')
    prim = [(t, c) for t, c in counts.items() if t.startswith('dil::')]
    for t, c in sorted(prim, key=lambda tc: -tc[1] * sizes[tc[0]])[:args.top]:
        print('  %6d x %6d = %9d  %s' % (c, sizes[t], c * sizes[t], t))
    print('\nprimitives total: %d objects, %d bytes' % (sum(c for _, c in prim),
                                                       sum(c * sizes[t] for t, c in prim)))


if __name__ == '__main__':
    main()
