#!/usr/bin/env python3
"""Lays out bundletool's base module from an aapt2 --proto-format link.

    aab_pack.py <proto.apk> <base.zip> <abi> <libmain.so> <gen dir> [--lane <abi> <so> <gen dir>]... [dex files...]

The proto APK's AndroidManifest.xml goes to manifest/, resources.pb and res/
stay where they are; lib/<abi>/ (each lane's libmain.so and shared libs),
assets/ and dex/classes*.dex are added as build.ps1's -Aab adds them.
build.sh --aab runs it, then bundletool build-bundle.
"""
import os
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from apk_pack import parse, read_assets, read_shared  # noqa: E402


def main():
    proto, base = sys.argv[1:3]
    lanes, dex = parse(sys.argv[3:])
    assets = read_assets(lanes[0][2])
    D = zipfile.ZIP_DEFLATED
    with zipfile.ZipFile(proto) as src, zipfile.ZipFile(base, 'w', D) as z:
        for info in src.infolist():
            name = 'manifest/AndroidManifest.xml' if info.filename == 'AndroidManifest.xml' else info.filename
            z.writestr(name, src.read(info.filename))
        for abi, so, gen in lanes:
            z.write(so, f'lib/{abi}/libmain.so')
            shared = read_shared(gen)
            for n in sorted(shared):
                z.write(shared[n], f'lib/{abi}/{n}')
        for p in sorted(assets):
            z.write(assets[p], f'assets/{p}')
        for i, d in enumerate(dex):
            z.write(d, 'dex/classes.dex' if i == 0 else f'dex/classes{i + 1}.dex')


if __name__ == '__main__':
    main()
