"""v10 stage 1: the case runners of v2.3 to v9 generate the controls through
tests/controls-core/gen-controls.ps1, now that they live in common/ and a style."""
import re, glob, os
ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
pat = re.compile(r"foreach \(\$ctl in Get-ChildItem \(Join-Path \$root 'dil\\controls'\) -Filter \*\.dil\) \{\r?\n"
                 r"    & \$dilc \$ctl\.FullName -o \$out \| Out-Null\r?\n"
                 r"    if \(\$LASTEXITCODE -ne 0\) \{ throw \"dilc failed on \$\(\$ctl\.Name\)\" \}\r?\n"
                 r"\}")
new = r"& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $out"
for f in sorted(glob.glob(os.path.join(ROOT, 'tools', 'dil-v*', 'cases.ps1'))):
    s = open(f, encoding='utf-8', newline='').read()
    s2, n = pat.subn(lambda m: new, s)
    print(os.path.relpath(f, ROOT), n)
    if n:
        open(f, 'w', encoding='utf-8', newline='').write(s2)
