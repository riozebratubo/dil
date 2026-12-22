"""Dilc --format over every .dil, .req, .qry and .nav in the
repository (build/ and chats/ aside).

For each file it checks that the formatter accepts it (no refusal: the tokens
of what it writes are the tokens of what it read), that formatting twice is the
same as formatting once, and counts how many lines it would change.

    python tools/dil-tooling/format-sweep.py [--dilc build/dilc/bin/dilc.exe] [--show N]

Exit status: 0 when every file passes both checks.
"""
import argparse
import difflib
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SKIP = {'build', 'chats', '.git', 'node_modules', 'out', 'third_party', '_deps'}
EXTS = ('.dil', '.req', '.qry', '.nav')


def files():
    for d, dirs, names in os.walk(ROOT):
        dirs[:] = [x for x in dirs if x not in SKIP]
        for n in names:
            if n.endswith(EXTS):
                yield os.path.join(d, n)


def run(dilc, args, data=None):
    p = subprocess.run([dilc, '--format'] + args, input=data, capture_output=True)
    return p.returncode, p.stdout, p.stderr.decode('utf-8', 'replace')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dilc', default=os.path.join(ROOT, 'build', 'dilc', 'bin', 'dilc.exe'))
    ap.add_argument('--show', type=int, default=0, help='print the diff of the first N changed files')
    a = ap.parse_args()

    total = refused = unstable = changed = lines = 0
    shown = 0
    for f in sorted(files()):
        total += 1
        rel = os.path.relpath(f, ROOT)
        src = open(f, 'rb').read()
        code, once, err = run(a.dilc, [f])
        if code != 0 or err.strip():
            # A file that does not lex (a deliberate error case) is left alone
            # and says so; that is not a formatter fault.
            if 'does not lex cleanly' in err:
                continue
            refused += 1
            print('REFUSED  %s: %s' % (rel, err.strip()))
            continue
        kind = os.path.splitext(f)[1][1:]
        code2, twice, err2 = run(a.dilc, ['--path', f], once)
        if code2 != 0 or twice != once:
            unstable += 1
            print('UNSTABLE %s %s' % (rel, err2.strip()))
            if shown < a.show:
                shown += 1
                d = difflib.unified_diff(once.decode('utf-8', 'replace').splitlines(),
                                         twice.decode('utf-8', 'replace').splitlines(), 'once', 'twice', lineterm='')
                print('\n'.join(list(d)[:40]))
            continue
        if once != src:
            changed += 1
            a_lines = src.decode('utf-8', 'replace').splitlines()
            b_lines = once.decode('utf-8', 'replace').splitlines()
            n = sum(1 for x in difflib.ndiff(a_lines, b_lines) if x.startswith('- '))
            lines += n
            if shown < a.show:
                shown += 1
                print('--- %s (%d lines)' % (rel, n))
                d = difflib.unified_diff(a_lines, b_lines, 'before', 'after', lineterm='', n=0)
                print('\n'.join(list(d)[:60]))

    print('\n%d files: %d refused, %d not idempotent, %d would change (%d lines)'
          % (total, refused, unstable, changed, lines))
    return 1 if refused or unstable else 0


if __name__ == '__main__':
    sys.exit(main())
