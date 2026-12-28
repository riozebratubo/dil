#!/usr/bin/env python3
"""Prints two lines about an app's AndroidManifest.json, for build.sh (build.ps1 reads it itself).

    android_manifest.py <project dir> [<variant>]

AndroidManifest[.<variant>].json is Android's optional platform manifest: its keys go over Manifest.json's,
as LinuxManifest.json's do on Linux, and "abis" lists the ABIs the app's APK and bundle carry. Line 1 is the
app's name from the two files ("" when neither gives one); line 2 the ABIs, space separated ("" when the
file has no "abis": the build's own default stands). dil/cmake/dil_manifest.cmake checks the file's other
keys when the project configures.
"""
import json
import os
import sys

ABIS = ('arm64-v8a', 'armeabi-v7a', 'x86_64')


def load(path):
    try:
        with open(path, encoding='utf-8-sig') as f:
            v = json.load(f)
    except ValueError as e:
        sys.exit(f'{os.path.basename(path)}: not JSON ({e})')
    if not isinstance(v, dict):
        sys.exit(f'{os.path.basename(path)}: not a JSON object')
    return v


def main():
    project = sys.argv[1]
    variant = sys.argv[2] if len(sys.argv) > 2 else ''
    merged = {}
    central = os.path.join(project, 'Manifest.json')
    if os.path.isfile(central):
        merged = load(central)
    leaf = f'AndroidManifest.{variant}.json' if variant else 'AndroidManifest.json'
    if variant and not os.path.isfile(os.path.join(project, leaf)):
        leaf = 'AndroidManifest.json'
    abis = []
    own = os.path.join(project, leaf)
    if os.path.isfile(own):
        own = load(own)
        merged.update(own)
        if 'abis' in own:
            abis = own['abis']
            if (not isinstance(abis, list) or not abis or len(set(map(str, abis))) != len(abis)
                    or any(a not in ABIS for a in abis)):
                sys.exit(f'{leaf}: abis is a list of one or more of {", ".join(ABIS)}, each once; '
                         'the first is the main lane')
    name = merged.get('name') or ''
    print(name if isinstance(name, str) else '')
    print(' '.join(abis))


if __name__ == '__main__':
    main()
