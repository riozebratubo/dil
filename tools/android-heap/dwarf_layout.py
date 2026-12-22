"""Rank the members of a C++ class by size, from DWARF in an unstripped .so.

Usage: python -I dwarf_layout.py <libmain.so> <ClassName> [--min-size N] [--top 30] [--ns ui]

Runs llvm-dwarfdump --name=<ClassName> --show-children, takes the definition whose
byte_size is largest (or the one whose qualified parent namespace matches --ns),
and sizes each direct member by the gap to the next member's offset (so padding
is charged to the member before it). Base classes are listed too.
"""
import argparse, os, re, subprocess

DD = os.path.expandvars(r'%LOCALAPPDATA%\Android\Sdk\ndk\27.0.12077973\toolchains\llvm'
                        r'\prebuilt\windows-x86_64\bin\llvm-dwarfdump.exe')
HDR = re.compile(r'^0x[0-9a-f]+:(\s+)(DW_TAG_\w+)')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('lib'); ap.add_argument('name')
    ap.add_argument('--top', type=int, default=30)
    args = ap.parse_args()
    out = subprocess.run([DD, '--name=' + args.name, '--show-children', '-c', args.lib],
                         capture_output=True, text=True).stdout.split('\n')
    # split into top-level definitions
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
    d = max(defs, key=size_of)
    total = size_of(d)
    ind = None; items = []; it = None
    for l in d[1:]:
        m = HDR.match(l)
        if m:
            if ind is None: ind = len(m.group(1))
            it = None
            if len(m.group(1)) == ind and m.group(2) in ('DW_TAG_member', 'DW_TAG_inheritance'):
                it = {'kind': 'base' if m.group(2) == 'DW_TAG_inheritance' else 'member'}
                items.append(it)
            continue
        if it is None: continue
        m = re.search(r'DW_AT_name\s+\("(.*)"\)', l)
        if m: it['name'] = m.group(1)
        m = re.search(r'DW_AT_type\s+\(0x[0-9a-f]+ "(.*)"\)', l)
        if m: it['type'] = m.group(1)
        m = re.search(r'DW_AT_data_member_location\s+\((0x[0-9a-f]+)\)', l)
        if m: it['off'] = int(m.group(1), 16)
    items = sorted([i for i in items if 'off' in i], key=lambda i: i['off'])
    for a, b in zip(items, items[1:] + [{'off': total}]):
        a['size'] = b['off'] - a['off']
    print('%s: %d bytes, %d members/bases' % (args.name, total, len(items)))
    for i in sorted(items, key=lambda i: -i['size'])[:args.top]:
        print('%9d  @%-8d %-6s %-36s %s' % (i['size'], i['off'], i['kind'], i.get('name', ''), i.get('type', '')))


if __name__ == '__main__':
    main()
