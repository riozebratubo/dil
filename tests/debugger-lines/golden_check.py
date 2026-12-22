"""The .dilmap of the kinds probe against its golden copy.

    py tests/debugger-lines/golden_check.py [--update]

Runs build/dilc/bin/dilc.exe --debug-lines on d2/kinds/kinds.dil into a scratch
folder, puts $ROOT for the repository's path, and compares the .dilmap with
golden/kinds.dil.dilmap (--update rewrites the golden). Also checks it parses
as JSON and that check_lines.py's rule holds on the generated .cpp.
"""
import json, os, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
DILC = os.path.join(ROOT, 'build', 'dilc', 'bin', 'dilc.exe')
SRC = os.path.join(HERE, 'kinds', 'kinds.dil')
GOLDEN = os.path.join(HERE, 'golden', 'kinds.dil.dilmap')


def main():
    out = tempfile.mkdtemp(prefix='dilmap-')
    r = subprocess.run([DILC, SRC, '-o', out, '--namespace', 'ui', '--controls', os.path.join(ROOT, 'dil', 'controls'),
                        '--style', 'material', '--debug-lines'], capture_output=True, text=True)
    if r.returncode:
        print(r.stderr)
        sys.exit(1)
    text = open(os.path.join(out, 'kinds.dil.dilmap'), encoding='utf-8').read()
    json.loads(text)   # must parse
    norm = text.replace(ROOT.replace('\\', '/'), '$ROOT').replace(out.replace('\\', '/'), '$OUT')
    if '--update' in sys.argv or not os.path.exists(GOLDEN):
        os.makedirs(os.path.dirname(GOLDEN), exist_ok=True)
        open(GOLDEN, 'w', encoding='utf-8', newline='\n').write(norm)
        print('golden written:', GOLDEN)
    else:
        want = open(GOLDEN, encoding='utf-8').read()
        if want != norm:
            import difflib
            sys.stdout.writelines(difflib.unified_diff(want.splitlines(True), norm.splitlines(True), 'golden', 'now'))
            print('FAILED: the .dilmap differs from the golden')
            sys.exit(1)
        print('dilmap matches the golden')
    r = subprocess.run([sys.executable, os.path.join(HERE, 'check_lines.py'), SRC, os.path.join(out, 'kinds.dil.cpp')])
    sys.exit(r.returncode)


if __name__ == '__main__':
    main()
