"""lint_perf.py -- dilc review 2026-10-19, tooling area: the linter's finding
de-duplication (dil_lint.cpp say(), added in 6f0ae01) is a linear scan over
every finding so far, i.e. O(n^2) in the number of findings. Measures
`--lint --check` against `--check` alone on generated files with N
`font.pixelSize: 14` Texts (one font-size-dp finding each) plus a comparable
file with N findings-free Texts, so the lint-only cost and its growth are
visible.

    python tests/regress/compiler-1019/tooling/lint_perf.py

Outputs under build/compiler-1019/tooling/lintperf/.
"""
import os
import subprocess
import time

ROOT = r'.'
DILC = os.environ.get('DILC_EXE') or os.path.join(ROOT, 'build', 'fix1019-tooling', 'dilc.exe')
OUT = os.path.join(ROOT, 'build', 'fix1019-tooling', 'probes', 'lintperf')
CTL = ['--controls', os.path.join(ROOT, 'dil', 'controls'), '--style', 'material']


def gen(n, findings):
    lines = ['LintPerf%d : Column {' % n, '    id: root']
    for i in range(n):
        if findings:
            lines.append('    Text { text: "t%d"; font.pixelSize: 14 }' % i)
        else:
            lines.append('    Text { text: "t%d"; font.pixelSize: 14sp }' % i)
    lines.append('}')
    return '\n'.join(lines) + '\n'


def timed(args):
    t0 = time.time()
    p = subprocess.run(args, capture_output=True)
    return time.time() - t0, p.returncode, p.stdout + p.stderr


def main():
    os.makedirs(OUT, exist_ok=True)
    print('%8s %10s %10s %10s %10s' % ('N', 'check', 'lint(0 f)', 'lint(N f)', 'findings'))
    for n in (1000, 4000, 16000, 32000):
        f1 = os.path.join(OUT, 'f%d.dil' % n)
        f0 = os.path.join(OUT, 'z%d.dil' % n)
        open(f1, 'w').write(gen(n, True))
        open(f0, 'w').write(gen(n, False))
        tc, rc, _ = timed([DILC, '--check', f1] + CTL)
        t0, rc0, out0 = timed([DILC, '--lint', f0] + CTL)
        t1, rc1, out1 = timed([DILC, '--lint', f1] + CTL)
        nf = out1.count(b'[font-size-dp]')
        print('%8d %9.2fs %9.2fs %9.2fs %10d   (rc %d/%d/%d)' % (n, tc, t0, t1, nf, rc, rc0, rc1))


if __name__ == '__main__':
    main()
