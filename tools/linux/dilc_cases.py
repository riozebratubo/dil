#!/usr/bin/env python3
"""The dilc compiler cases, on Linux: what each tests/*/cases.ps1 does, in one runner.

    dilc_cases.py [--dilc PATH] [--filter STR] [--no-syntax] [-q] [version dir ...]

Every runner is the same protocol: each cases/*.dil starts with `// expect: ok | warning: <text> | <error text>`
(v10 adds `// style: material|simple|both`); `ok` and `warning:` cases must also compile their generated C++ under
clang -Wall -Wextra with no diagnostic (the Windows runners use the NDK's clang for arm64; this uses the host's
clang, -fsyntax-only, with and without DIL_PREVIEW). Output goes to build/dilc-cases/<version>[/<style>]/.
Line endings and path separators in dilc's messages are normalised before comparing.
"""
import argparse
import concurrent.futures
import glob
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
VERSIONS = ['tests/runtime-png', 'tests/runtime-anim', 'tests/lang-logic-types', 'tests/runtime-layout', 'tests/runtime-input',
            'tests/runtime-visuals', 'tests/runtime-anim-states', 'tests/runtime-models-views', 'tests/controls-core',
            'tests/runtime-platform', 'tests/text-strings', 'tests/runtime-notify']


def norm(s):
    return s.replace('\r\n', '\n').replace('\\', '/')


def gen_controls(dilc, out, style):
    """dilc over every control of a style, the style's own file winning over common/ (gen-controls.ps1)."""
    ctl = os.path.join(ROOT, 'dil/controls')
    files = {}
    for d in ('common', style):
        for f in glob.glob(os.path.join(ctl, d, '*.dil')):
            files[os.path.basename(f)] = f
    os.makedirs(out, exist_ok=True)
    for name in sorted(files):
        r = subprocess.run([dilc, files[name], '-o', out, '--controls', ctl, '--style', style], capture_output=True, text=True)
        if r.returncode != 0:
            sys.exit('dilc failed on control %s (%s):\n%s' % (name, style, r.stdout + r.stderr))


def syntax(cpp, out):
    for defs in ([], ['-DDIL_PREVIEW']):
        r = subprocess.run(['clang++', '-fsyntax-only', '-std=c++17', '-fno-exceptions', '-fno-rtti', '-Wall', '-Wextra'] + defs +
                           ['-I' + ROOT, '-I' + out, cpp], capture_output=True, text=True)
        diag = (r.stdout + r.stderr).strip()
        if r.returncode != 0 or diag:
            return False, diag or 'clang failed without a word'
    return True, 'generated C++ is clean under clang -Wall -Wextra'


def run_case(dilc, case, style, out, version, check):
    with open(case, encoding='utf-8') as f:
        head = [f.readline().rstrip('\n'), f.readline().rstrip('\n')]
    expect = re.sub(r'^//\s*expect:\s*', '', head[0]).strip()
    name = os.path.basename(case)
    cmd = [dilc, case, '-o', out]
    if True:
        cmd += ['--controls', os.path.join(ROOT, 'dil/controls'), '--style', style]
    if name.startswith('regex_'):
        cmd.append('--regex')
    r = subprocess.run(cmd, capture_output=True, text=True)
    log = norm((r.stdout + r.stderr).strip())
    warned = ': warning: ' in log
    detail = log
    if expect == 'ok' or expect.startswith('warning:'):
        if expect == 'ok':
            ok = r.returncode == 0 and not warned
        else:
            ok = r.returncode == 0 and warned and expect[8:].strip() in log
        if ok and check:
            cpp = os.path.join(out, os.path.splitext(name)[0] + '.dil.cpp')
            ok, note = syntax(cpp, out)
            detail = (log + '\n' + note) if log else note
    else:
        ok = r.returncode != 0 and norm(expect) in log
    return ok, expect, detail


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dilc', default=os.environ.get('DILC', os.path.join(ROOT, 'build/dilc/bin/dilc')))
    ap.add_argument('--filter', default='')
    ap.add_argument('--no-syntax', action='store_true')
    ap.add_argument('-q', action='store_true')
    ap.add_argument('versions', nargs='*')
    a = ap.parse_args()
    if not os.path.exists(a.dilc):
        sys.exit('no dilc at %s (./build.sh --tools)' % a.dilc)
    versions = a.versions or VERSIONS
    total = failed = 0
    for v in versions:
        v = os.path.relpath(os.path.join(ROOT, v.rstrip('/')), ROOT).replace(os.sep, '/')
        cases = sorted(glob.glob(os.path.join(ROOT, v, 'cases', '*.dil')))
        if not cases:
            continue
        outs = {}
        jobs = []
        for case in cases:
            if a.filter and a.filter not in os.path.basename(case):
                continue
            with open(case, encoding='utf-8') as f:
                f.readline()
                second = f.readline()
            styles = ['material']
            m = re.match(r'^//\s*style:\s*(\w+)', second)
            if m:
                styles = ['material', 'simple'] if m.group(1) == 'both' else [m.group(1)]
            for st in styles:
                if st not in outs:
                    outs[st] = os.path.join(ROOT, 'build/dilc-cases', v, st)
                    gen_controls(a.dilc, outs[st], st)
                jobs.append((case, st, len(styles) > 1))
        with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as ex:
            results = list(ex.map(lambda j: run_case(a.dilc, j[0], j[1], outs[j[1]], v, not a.no_syntax), jobs))
        vf = 0
        for (case, st, multi), (ok, expect, detail) in zip(jobs, results):
            total += 1
            label = os.path.basename(case) + (' [%s]' % st if multi else '')
            if ok:
                if not a.q:
                    print('PASS  %s/%s' % (v, label))
            else:
                failed += 1
                vf += 1
                print('FAIL  %s/%s   (expected: %s)' % (v, label, expect))
                for line in detail.split('\n')[:12]:
                    print('      ' + line)
        print('%s: %d cases, %d failed' % (v, len(jobs), vf))
    print('%s' % ('all %d cases passed' % total if not failed else '%d of %d case(s) failed' % (failed, total)))
    sys.exit(min(failed, 255))


main()
