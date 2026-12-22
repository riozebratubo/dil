"""sibling_perf.py -- dilc review 2026-10-19 fix round, area s3: `--check` on a
Column with N plain Text siblings (tooling report: quadratic in siblings).

    python tests/regress/compiler-1019/s3/fix/sibling_perf.py [dilc.exe] [N ...]

Writes the inputs under build/fix1019-s3/sibperf/ and prints the time per N.
"""
import os
import subprocess
import sys
import time

ROOT = r'.'
DILC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build', 'fix1019-s3', 'dilc.exe')
NS = [int(a) for a in sys.argv[2:]] or [1000, 4000, 8000, 16000]
OUT = os.path.join(ROOT, 'build', 'fix1019-s3', 'sibperf')
KIND = os.environ.get('SIB_KIND', 'Column')
CTL = ['--controls', os.path.join(ROOT, 'dil', 'controls'), '--style', 'material']


def gen(n):
    lines = ['SibPerf%d : %s {' % (n, KIND), '    id: root']
    for i in range(n):
        lines.append('    Text { text: "t%d"; font.pixelSize: 14sp%s }' % (i, '; Layout.fillWidth: true' if 'Layout' in KIND else ''))
    lines.append('}')
    return '\n'.join(lines) + '\n'


def main():
    os.makedirs(OUT, exist_ok=True)
    for n in NS:
        f = os.path.join(OUT, 'sib%s%d.dil' % (KIND, n))
        open(f, 'w').write(gen(n))
        t0 = time.time()
        p = subprocess.run([DILC, '--check', f] + CTL, capture_output=True)
        dt = time.time() - t0
        print('%8d %9.2fs rc %d %s' % (n, dt, p.returncode, (p.stdout + p.stderr)[:200]))
        sys.stdout.flush()


if __name__ == '__main__':
    main()
