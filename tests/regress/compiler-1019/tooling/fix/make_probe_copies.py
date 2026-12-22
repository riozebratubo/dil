"""Copies the review's tooling probe scripts into this fix/ directory, pointed at
build/fix1019-tooling/dilc.exe and writing under build/fix1019-tooling/probes/,
so the review's own outputs under build/compiler-1019/tooling/ stay as they
were (the fix round's before/after comparison).

    python tests/regress/compiler-1019/tooling/fix/make_probe_copies.py
"""
import os

FIX = os.path.dirname(os.path.abspath(__file__))
TOOLING = os.path.dirname(FIX)

for name in ('svg_probes.py', 'misc_probes.sh', 'pot_cat_probes.sh', 'cli_probes.sh', 'uni_probes.sh',
             'fmt_hand.sh', 'lint_perf.py'):
    s = open(os.path.join(TOOLING, name), encoding='utf-8').read()
    s = s.replace("os.path.join(ROOT, 'build', 'dilc-host', 'dilc.exe')",
                  "os.path.join(ROOT, 'build', 'fix1019-tooling', 'dilc.exe')")
    s = s.replace('$ROOT/build/dilc-host/dilc.exe', '$ROOT/build/fix1019-tooling/dilc.exe')
    s = s.replace("os.path.join(ROOT, 'build', 'compiler-1019', 'tooling'",
                  "os.path.join(ROOT, 'build', 'fix1019-tooling', 'probes'")
    s = s.replace('$ROOT/build/compiler-1019/tooling/', '$ROOT/build/fix1019-tooling/probes/')
    # The inputs stay where the review put them: one directory up from here.
    s = s.replace('HERE = os.path.dirname(os.path.abspath(__file__))',
                  'HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))')
    s = s.replace('HERE="$(cd "$(dirname "$0")" && pwd)"', 'HERE="$(cd "$(dirname "$0")/.." && pwd)"')
    # uni_probes: only the fix round's binary (it now embeds the manifest).
    s = s.replace('for exe in "$ROOT/build/fix1019-tooling/dilc.exe" "$ROOT/build/dilc/bin/dilc.exe"; do',
                  'for exe in "$ROOT/build/fix1019-tooling/dilc.exe"; do')
    with open(os.path.join(FIX, name), 'w', encoding='utf-8', newline='\n') as f:
        f.write(s)
    print('wrote', os.path.join(FIX, name))
