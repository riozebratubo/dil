#!/usr/bin/env python3
"""Generated code from HEAD's dilc vs the working tree's.

For every configured app build dir (build/<abi>-<app>) it takes the dilc command
lines ninja would run (`ninja -t commands`), runs each one twice -- with the
baseline dilc (built from HEAD by `req-build-dilc.ps1` in a worktree) and with the
current one -- into two scratch directories, and compares every file byte for byte.

    python tests/qry-core/stage5_gen_diff.py [--only notes,sql] [--keep]

A .qry source, or a --queries flag, is a HEAD-unknown feature: those commands are
run with the current dilc only (reported as `new-only`), since the baseline would
just say "unknown option".
"""
import argparse
import filecmp
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
NINJA = os.path.expandvars(r'%LOCALAPPDATA%\Android\Sdk\cmake\3.22.1\bin\ninja.exe')
BASE_DILC = os.path.join(ROOT, 'build', 'sql-stage5', 'head', 'build', 'dilc-host', 'dilc.exe')
NEW_DILC = os.path.join(ROOT, 'build', 'dilc', 'bin', 'dilc.exe')
WORK = os.path.join(ROOT, 'build', 'sql-stage5', 'gen')

CMD = re.compile(r'^cmd\.exe /C "cd /D (?P<cwd>[^&]+?) && (?P<dilc>\S*dilc\.exe) (?P<args>.*)"$')


def commands(build_dir):
    out = subprocess.run([NINJA, '-C', build_dir, '-t', 'commands'], capture_output=True, text=True).stdout
    for line in out.splitlines():
        m = CMD.match(line.strip())
        if m and ' -o ' in m.group('args') and 'make_directory' not in line:
            yield m.group('cwd'), m.group('args')


def run(dilc, cwd, args, outdir):
    args = re.sub(r'(?<= -o )\S+', outdir.replace('\\', '/'), args, count=1)
    r = subprocess.run(f'"{dilc}" {args}', shell=True, cwd=cwd, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def tree_diff(a, b):
    """Names whose contents differ, plus names only on one side."""
    diffs = []
    names = set(os.listdir(a)) | set(os.listdir(b))
    for n in sorted(names):
        pa, pb = os.path.join(a, n), os.path.join(b, n)
        if not os.path.exists(pa) or not os.path.exists(pb):
            diffs.append((n, 'only-' + ('new' if os.path.exists(pb) else 'base')))
        else:
            # `#line` directives carry the output path; the two runs write to
            # different scratch dirs, so blank that out before comparing.
            da = open(pa, 'rb').read().replace(a.replace(os.sep, '/').encode(), b'<OUT>')
            db = open(pb, 'rb').read().replace(b.replace(os.sep, '/').encode(), b'<OUT>')
            if da != db:
                diffs.append((n, 'differs'))
    return diffs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--only', default='')
    ap.add_argument('--keep', action='store_true')
    opt = ap.parse_args()
    only = [s for s in opt.only.split(',') if s]

    for exe in (BASE_DILC, NEW_DILC):
        if not os.path.exists(exe):
            sys.exit('missing ' + exe)
    shutil.rmtree(WORK, ignore_errors=True)

    total = same = differ = new_only = failed = 0
    report = []
    for d in sorted(os.listdir(os.path.join(ROOT, 'build'))):
        if not re.match(r'^(arm64-v8a|armeabi-v7a|x86_64)-', d):
            continue
        if only and not any(o in d for o in only):
            continue
        bd = os.path.join(ROOT, 'build', d)
        if not os.path.exists(os.path.join(bd, 'build.ninja')):
            continue
        n_app = 0
        for i, (cwd, args) in enumerate(commands(bd)):
            n_app += 1
            total += 1
            src = args.split()[0]
            brand_new = src.endswith('.qry') or '--queries' in args or '--with' in args
            new_out = os.path.join(WORK, d, str(i), 'new')
            base_out = os.path.join(WORK, d, str(i), 'base')
            os.makedirs(new_out, exist_ok=True)
            os.makedirs(base_out, exist_ok=True)
            rc_n, log_n = run(NEW_DILC, cwd, args, new_out)
            if brand_new:
                new_only += 1
                if rc_n:
                    failed += 1
                    report.append(f'{d}: {src}: current dilc FAILED\n{log_n[:400]}')
                continue
            rc_b, log_b = run(BASE_DILC, cwd, args, base_out)
            if rc_n != rc_b:
                failed += 1
                report.append(f'{d}: {src}: exit codes differ (base {rc_b}, new {rc_n})\n{log_b[:300]}\n{log_n[:300]}')
                continue
            dd = tree_diff(base_out, new_out)
            if dd:
                differ += 1
                report.append(f'{d}: {src}: ' + ', '.join(f'{n} {k}' for n, k in dd))
            else:
                same += 1
        print(f'{d}: {n_app} dilc commands', flush=True)

    print(f'\ntotal {total}: identical {same}, differ {differ}, new-only {new_only}, failed {failed}')
    for r in report:
        print(r)
    if not opt.keep and not differ and not failed:
        pass  # scratch output is kept anyway (intermediary artifacts policy)
    sys.exit(1 if differ or failed else 0)


if __name__ == '__main__':
    main()
