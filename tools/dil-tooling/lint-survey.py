"""`dilc --check-app --all --lint` over every app project in
the repository, with each app's own options, and a count of findings per rule.

    python tools/dil-tooling/lint-survey.py [--rule <id>] [--show N]

--rule prints that rule's findings (the first N); without it, the first N
findings of every rule.
"""
import argparse
import collections
import os
import re
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DILC = os.path.join(ROOT, 'build', 'dilc', 'bin', 'dilc.exe')
APPS = ['samples', 'converted', 'apps']


def projects():
    for top in APPS:
        base = os.path.join(ROOT, top)
        for d in sorted(os.listdir(base)):
            cm = os.path.join(base, d, 'CMakeLists.txt')
            if os.path.exists(cm) and 'dil_app(' in open(cm, encoding='utf-8', errors='replace').read() + \
                    open(cm, encoding='utf-8', errors='replace').read().replace('dil_android_app(', 'dil_app('):
                yield os.path.join(base, d)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--rule')
    ap.add_argument('--show', type=int, default=3)
    a = ap.parse_args()
    by_rule = collections.defaultdict(list)
    errors = []
    for p in projects():
        r = subprocess.run([DILC, '--check-app', '--all', '--lint', '--controls',
                            os.path.join(ROOT, 'dil', 'controls'), p], capture_output=True)
        text = (r.stdout + r.stderr).decode('utf-8', 'replace')
        for line in text.splitlines():
            m = re.search(r'\[([a-z0-9-]+)\]\s*$', line)
            if m:
                by_rule[m.group(1)].append(os.path.relpath(line.strip(), ROOT) if os.path.isabs(line) else line.strip())
            elif ': error:' in line:
                errors.append(line.strip())
    for rule in sorted(by_rule, key=lambda k: -len(by_rule[k])):
        if a.rule and rule != a.rule:
            continue
        print('%-22s %d' % (rule, len(by_rule[rule])))
        for x in by_rule[rule][:a.show]:
            print('    ' + x[:230])
    if errors:
        print('\n%d compile errors (not the linter\'s):' % len(errors))
        for e in errors[:5]:
            print('    ' + e[:200])


if __name__ == '__main__':
    main()
