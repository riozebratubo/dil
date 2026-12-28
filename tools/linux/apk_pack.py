#!/usr/bin/env python3
"""Adds the native library, assets, shared libs and dex to the aapt2-linked APK.

    apk_pack.py <apk> <abi> <libmain.so> <gen dir> [--lane <abi> <libmain.so> <gen dir>]... [dex files...]

Reads gen/*.dil.assets ("<path>\\t<file>") and gen/dil_shared_libs.txt, as
build.ps1's step 4 does. Fonts are stored; everything else is deflated. Each
--lane (a second ABI of build.sh) adds another ABI's libmain.so and its own shared libs;
assets and dex are the first lane's.
"""
import glob
import os
import sys
import zipfile


def read_assets(gen):
    assets = {}
    for lst in sorted(glob.glob(os.path.join(gen, '*.dil.assets'))):
        for line in open(lst, encoding='utf-8').read().splitlines():
            if not line.strip():
                continue
            parts = line.split('\t', 1)
            if len(parts) != 2:
                continue
            path, f = parts
            if not os.path.exists(f):
                raise SystemExit(f'{os.path.basename(lst)}: there is no file at {f}')
            if path in assets and assets[path] != f:
                raise SystemExit(f'two .dil files both want assets/{path}: {assets[path]} and {f}')
            assets[path] = f
    return assets


def read_shared(gen):
    shared = {}
    sl = os.path.join(gen, 'dil_shared_libs.txt')
    if os.path.exists(sl):
        for line in open(sl, encoding='utf-8').read().splitlines():
            if not line.strip():
                continue
            parts = line.split('\t', 1)
            if len(parts) != 2:
                continue
            if not os.path.exists(parts[1]):
                raise SystemExit(f'dil_shared_libs.txt: there is no library at {parts[1]}')
            shared[parts[0]] = parts[1]
    return shared


def parse(argv):
    """<abi> <so> <gen> [--lane abi so gen]... [rest...] -> lanes, rest"""
    lanes = [tuple(argv[0:3])]
    rest = []
    i = 3
    while i < len(argv):
        if argv[i] == '--lane':
            lanes.append(tuple(argv[i + 1:i + 4]))
            i += 4
        else:
            rest.append(argv[i])
            i += 1
    return lanes, rest


def main():
    apk = sys.argv[1]
    lanes, dex = parse(sys.argv[2:])
    gen = lanes[0][2]
    assets = read_assets(gen)

    D = zipfile.ZIP_DEFLATED
    shared_count = 0
    with zipfile.ZipFile(apk, 'a', D, compresslevel=9) as z:
        for abi, so, lane_gen in lanes:
            z.write(so, f'lib/{abi}/libmain.so', D)
            shared = read_shared(lane_gen)
            shared_count += len(shared)
            for n in sorted(shared):
                z.write(shared[n], f'lib/{abi}/{n}', D)
        for p in sorted(assets):
            z.write(assets[p], f'assets/{p}', zipfile.ZIP_STORED if p.lower().endswith(('.ttf', '.otf', '.ttc')) else D)
        for i, d in enumerate(dex):
            z.write(d, 'classes.dex' if i == 0 else f'classes{i + 1}.dex', D)

    if assets:
        print(f'packed {len(assets)} asset(s) into assets/')
    if shared_count:
        print(f'packed {shared_count} shared librar{"y" if shared_count == 1 else "ies"} into lib/')
    if dex:
        print(f'packed {len(dex)} dex file(s): {sum(os.path.getsize(d) for d in dex):,} bytes')


if __name__ == '__main__':
    main()
