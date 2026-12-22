# Extracts the public surface of DIL control files, for writing docs/dil_controls.
#
#     python tools/docs-guides/dil-controls/extract_api.py dil/controls/common/button.dil [...]
#     python tools/docs-guides/dil-controls/extract_api.py --all > api.txt
#
# For each file: the leading comment block, then every component declaration
# (`Name : Base {`) and, at the component's own level (depth 1), its
# property / signal / function / slot / enum lines with the comment lines just
# above them. `native { ... }` blocks and function bodies are skipped.

import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))
DIRS = ['common', 'material', 'materialyou', 'fluent', 'cupertino', 'material2',
        'simple', 'nav', 'audio', 'inbound']

DECL = re.compile(r'^\s*(global\s+)?([A-Z]\w*)\s*:\s*([A-Z][\w.]*)\s*\{')
MEMBER = re.compile(r'^\s*(readonly\s+|required\s+|default\s+)*(property|signal|callback|function|slot|enum)\b')


def strip_strings(line):
    return re.sub(r'"(\\.|[^"\\])*"', '""', line)


def extract(path, out):
    with open(path, encoding='utf-8') as f:
        lines = f.read().splitlines()
    rel = os.path.relpath(path, ROOT).replace('\\', '/')
    out.append('=' * 78)
    out.append(rel + '  (%d lines)' % len(lines))
    out.append('=' * 78)
    i = 0
    while i < len(lines) and (lines[i].startswith('//') or not lines[i].strip()):
        out.append(lines[i])
        i += 1
    depth = 0
    comments = []
    skip_until_depth = None
    for raw in lines[i:]:
        code = strip_strings(raw.split('//')[0] if not raw.strip().startswith('//') else '')
        stripped = raw.strip()
        if skip_until_depth is None:
            if stripped.startswith('//'):
                if depth <= 1:
                    comments.append(raw)
            elif depth == 0 and DECL.match(raw):
                out.append('')
                out.extend(comments)
                out.append(raw)
                comments = []
            elif depth == 0 and re.match(r'^\s*(enum|struct)\b', raw):
                out.append('')
                out.extend(comments)
                out.append(raw)
                comments = []
            elif depth == 1 and MEMBER.match(raw) and re.search(r'(property\s+[\w<>.]+\s+|function\s+|callback\s+|signal\s+)dil_', raw):
                comments = []
            elif depth == 1 and MEMBER.match(raw):
                out.extend(comments)
                out.append(raw)
                comments = []
            elif depth == 1 and re.match(r'^\s*[a-zA-Z_.]+\s*:\s*\S', raw) and not raw.rstrip().endswith('{'):
                # a root property binding, e.g. `implicitHeight: ...` -- show it short
                out.append('    ' + stripped[:110] + ('  ...' if len(stripped) > 110 else ''))
                comments = []
            elif stripped == '':
                comments = []
            else:
                comments = []
        opens = code.count('{')
        closes = code.count('}')
        if skip_until_depth is None:
            if (re.match(r'^\s*native\s*\{', raw) or
                    (depth >= 1 and re.match(r'^\s*function\b', raw) and opens > closes)):
                skip_until_depth = depth
        depth += opens - closes
        if skip_until_depth is not None and depth <= skip_until_depth:
            skip_until_depth = None
    out.append('')


def main(argv):
    out = []
    if argv and argv[0] == '--all':
        for d in DIRS:
            base = os.path.join(ROOT, 'dil', 'controls', d)
            for name in sorted(os.listdir(base)):
                if name.endswith('.dil'):
                    extract(os.path.join(base, name), out)
    else:
        for p in argv:
            extract(p, out)
    sys.stdout.reconfigure(encoding='utf-8')
    print('\n'.join(out))


if __name__ == '__main__':
    main(sys.argv[1:])
