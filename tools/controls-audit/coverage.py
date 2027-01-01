"""Which controls in dil/controls/common the audit pictures, the probes and the
tests never mention. A control missing from the pictures has never been looked
at in eight styles; one missing from the probes has had no key/wheel/edge run.

    python tools/controls-audit/coverage.py
"""
import glob
import os
import re

ROOT = os.path.normpath(os.path.join(os.path.dirname(__file__), '..', '..'))


def read_all(patterns):
    out = []
    for pattern in patterns:
        for path in glob.glob(os.path.join(ROOT, pattern), recursive=True):
            with open(path, encoding='utf-8', errors='replace') as f:
                out.append(f.read())
    return '\n'.join(out)


def main():
    names = {}
    for path in glob.glob(os.path.join(ROOT, 'dil/controls/common/*.dil')):
        with open(path, encoding='utf-8', errors='replace') as f:
            text = f.read()
        for m in re.finditer(r'^(?:export\s+)?(?:global\s+)?([A-Z]\w+)\s*(?::\s*\w+\s*)?\{', text, re.M):
            names[m.group(1)] = (os.path.basename(path), text.count('\n'))
    pics = read_all(['samples/controlsgallery/**/*.dil', 'tools/controls-audit/pictures/*.dil'])
    probes = read_all(['tools/controls-audit/probes/*.dil'])
    tests = read_all(['tests/**/*.dil'])
    print(f'{"control":28}{"file":32}lines  pictures probes tests')
    for name, (file, lines) in sorted(names.items()):
        word = r'\b' + name + r'\b'
        in_pics = bool(re.search(word, pics))
        in_probes = bool(re.search(word, probes))
        in_tests = len(re.findall(word + r'\s*\{', tests))
        if not in_pics or not in_probes:
            print(f'{name:28}{file:32}{lines:5}  {"yes" if in_pics else "NO":8} {"yes" if in_probes else "NO":6} {in_tests}')


if __name__ == '__main__':
    main()
