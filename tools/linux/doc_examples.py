#!/usr/bin/env python3
"""tests/runtime-platform/doc-examples.ps1 on Linux: compiles every DIL example in dil/README.md and README.md with dilc,
and syntax-checks the C++ it writes (and every ```cpp checked block) with clang -Wall -Wextra.

    doc_examples.py [--dilc PATH] [--line N] [--no-syntax] [-q] [doc ...]

The same rules as the PowerShell (read its header): ```dil blocks are examples unless the fence says
`fragment`; a block that declares nothing at file scope is compiled inside `DocExample : Item { }`. PowerShell's
-match is case-insensitive, and so are the patterns here. The syntax check uses this machine's clang (the Windows
runner uses the NDK's for arm64); the flags are the same.
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


def whole_file(body):
    for l in body:
        if re.match(r'^[A-Z]\w*\s*:\s*[A-Z]\w*\s*\{', l, re.I) or re.match(r'^(struct|enum|global|import|native)\b', l, re.I):
            return True
    return False


def syntax(cpp, out):
    r = subprocess.run(['clang++', '-fsyntax-only', '-std=c++17', '-fno-exceptions', '-fno-rtti', '-Wall', '-Wextra',
                        '-I' + ROOT, '-I' + out, '-I' + os.path.join(ROOT, 'samples/demo'),
                        '-I' + os.path.join(ROOT, 'tests/net-core'), cpp], capture_output=True, text=True)
    diag = (r.stdout + r.stderr).strip()
    return r.returncode == 0 and not diag, diag


def write_cpp(body, path):
    includes, rest = [], []
    for l in body:
        (includes if re.match(r'^\s*#include\b', l, re.I) else rest).append(l.strip() if re.match(r'^\s*#include\b', l) else l)
    declares = False
    for l in rest:
        if re.match(r'^(namespace|struct|class|enum|union|template|using|typedef|extern|static|inline|constexpr|void|int|bool|'
                    r'float|double|char|unsigned|#define)\b', l, re.I) or \
                re.match(r'^[A-Za-z_][\w:<>,&*\s]*\b\w+\s*\([^;{]*\)\s*(const\s*)?$', l, re.I):
            declares = True
            break
    text = ['#include "doc_cpp_preamble.h"', ''] + includes
    if includes:
        text.append('')
    text += rest if declares else ['void doc_example()', '{'] + rest + ['}']
    open(path, 'w', encoding='utf-8').write('\n'.join(text) + '\n')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dilc', default=os.environ.get('DILC', os.path.join(ROOT, 'build/dilc/bin/dilc')))
    ap.add_argument('--line', type=int, default=0)
    ap.add_argument('--no-syntax', action='store_true')
    ap.add_argument('-q', action='store_true')
    ap.add_argument('docs', nargs='*', default=['dil/README.md', 'README.md'])
    a = ap.parse_args()
    dilc = a.dilc
    out = os.path.join(ROOT, 'build/doc-examples')
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    controls = os.path.join(ROOT, 'dil/controls')
    shutil.copytree(os.path.join(ROOT, 'samples/demo/images'), os.path.join(out, 'images'))
    shutil.copytree(os.path.join(ROOT, 'samples/icons/icons'), os.path.join(out, 'icons'))
    for f in ('stat_card.dil', 'note_card.dil'):
        shutil.copy(os.path.join(ROOT, 'samples/demo', f), out)
        subprocess.run([dilc, os.path.join(out, f), '-o', out, '--controls', controls, '--style', 'material'],
                       check=True, capture_output=True)
    check = not a.no_syntax
    if check:
        files = {}
        for d in ('common', 'material'):
            for f in glob.glob(os.path.join(controls, d, '*.dil')):
                files[os.path.basename(f)] = f
        for n in sorted(files):
            subprocess.run([dilc, files[n], '-o', out, '--controls', controls, '--style', 'material'], check=True,
                           capture_output=True)

    examples = []
    for doc in a.docs:
        lines = open(os.path.join(ROOT, doc), encoding='utf-8-sig').read().replace('\r\n', '\n').split('\n')
        inside = take = False
        start, body, kind = 0, [], 'dil'
        for i, l in enumerate(lines):
            m = re.match(r'^```(\S*)\s*(.*)$', l)
            if not inside and m:
                inside = True
                lang, info = m.group(1), m.group(2)
                take = lang.lower() == 'dil' and not re.search(r'\bfragment\b', info, re.I)
                kind = 'dil'
                if lang.lower() == 'cpp' and re.search(r'\bchecked\b', info, re.I):
                    take, kind = True, 'cpp'
                start, body = i + 1, []
                continue
            if inside and re.match(r'^```\s*$', l):
                inside = False
                if take and (not a.line or a.line == start):
                    examples.append((doc, start, body, kind))
                continue
            if inside:
                body.append(l)

    failed = 0
    for doc, line, body, kind in examples:
        tag = re.sub(r'[\\/.]', '_', doc) + '_%d' % line
        where = '%s:%d' % (doc, line)
        if kind == 'cpp':
            cpp = os.path.join(out, tag + '.cpp')
            write_cpp(body, cpp)
            if not check:
                continue
            ok, note = syntax(cpp, out)
        else:
            path = os.path.join(out, tag + '.dil')
            text = '\n'.join(body) if whole_file(body) else 'DocExample : Item {\n' + '\n'.join('    ' + l for l in body) + '\n}'
            open(path, 'w', encoding='utf-8').write(text + '\n')
            r = subprocess.run([dilc, path, '-o', out, '--controls', controls, '--style', 'material'],
                               capture_output=True, text=True)
            note = (r.stdout + r.stderr).strip()
            ok = r.returncode == 0 and ': warning: ' not in note
            if ok and check:
                ok, d = syntax(os.path.join(out, tag + '.dil.cpp'), out)
                if d:
                    note = (note + '\n' + d) if note else d
        if ok:
            if not a.q:
                print('PASS  ' + where)
        else:
            failed += 1
            print('FAIL  ' + where)
            for l in note.split('\n')[:6]:
                print('      ' + l)
    print()
    print('%d of %d example(s) failed' % (failed, len(examples)) if failed else 'all %d examples compiled' % len(examples))
    sys.exit(min(failed, 255))


main()
