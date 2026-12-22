#!/usr/bin/env python3
"""Prints a project's variants, one per line, as its CMakeLists.txt lists them.

    tools/variants.py <project dir> <repo root>

The list is set(DIL_APP_VARIANTS ...) in the project's CMakeLists.txt; a
${NAME} in it is expanded from a set(NAME ...) there or in dil/CMakeLists.txt
(DIL_STYLES is there). build.sh --variant all uses it; tools/variants.ps1 is
the same for build.ps1 -Variant all.
"""
import os
import re
import sys


def cmake_sets(path):
    sets = {}
    if not os.path.exists(path):
        return sets
    with open(path, encoding='utf-8') as f:
        text = '\n'.join(re.sub(r'#.*$', '', line) for line in f.read().splitlines())
    for m in re.finditer(r'(?is)\bset\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s+([^)]*)\)', text):
        sets[m.group(1)] = m.group(2).split()
    return sets


def main():
    project, root = sys.argv[1], sys.argv[2]
    own = cmake_sets(os.path.join(project, 'CMakeLists.txt'))
    dil = cmake_sets(os.path.join(root, 'dil', 'CMakeLists.txt'))
    if 'DIL_APP_VARIANTS' not in own:
        sys.exit('%s/CMakeLists.txt lists no variants: --variant all needs a set(DIL_APP_VARIANTS ...) there' % project)

    def expand(items, depth):
        for it in items:
            m = re.fullmatch(r'\$\{([A-Za-z_][A-Za-z0-9_]*)\}', it)
            if not m:
                yield it.strip('"')
                continue
            name = m.group(1)
            vals = own.get(name, dil.get(name))
            if vals is None:
                sys.exit('DIL_APP_VARIANTS names ${%s}, which neither CMakeLists.txt sets' % name)
            if depth > 8:
                sys.exit('DIL_APP_VARIANTS: ${%s} expands too deep' % name)
            yield from expand(vals, depth + 1)

    seen = []
    for v in expand(own['DIL_APP_VARIANTS'], 0):
        if v not in seen:
            seen.append(v)
    if not seen:
        sys.exit('%s/CMakeLists.txt: DIL_APP_VARIANTS is empty' % project)
    print('\n'.join(seen))


if __name__ == '__main__':
    main()
