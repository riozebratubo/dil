# Gives the .qry suites and dtests `-Dilc <exe>` and `-Work <dir>` (qry fix round,
# dilc review 2026-10-19): an agent's own dilc and work dir instead of
# build\dilc-host and the shared build\<suite>. Defaults keep the old behaviour.
import re
import sys

files = [
    'tests/qry-core/qry-error-test.ps1',
    'tests/qry-core/qry-element-error-test.ps1',
    'tests/qry-legacy/legacy-error-test.ps1',
    'tests/qry-legacy/legacy-dtest.ps1',
    'tests/qry-core/qry-unit-dtest.ps1',
    'tests/qry-core/qry-gen-dtest.ps1',
    'tests/qry-core/qry-map-dtest.ps1',
    'tests/qry-core/qry-g2-dtest.ps1',
    'tests/qry-core/qry-async-dtest.ps1',
    'tests/qry-core/qry-element-dtest.ps1',
]
for p in files:
    s = open(p, encoding='utf-8').read()
    if '$DilcExe' in s:
        print('skip (done)', p)
        continue
    m = re.search(r'^param\((.*)\)\s*$', s, re.M)
    assert m, p
    s = s[:m.start()] + 'param(' + m.group(1) + ", [string] $DilcExe = '', [string] $WorkDir = '')" + s[m.end():]
    n = 0
    def work(mm):
        global n
        n += 1
        return "$work = if ($WorkDir) { $WorkDir } else { Join-Path $root '" + mm.group(1) + "' }"
    s = re.sub(r"\$work = Join-Path \$root '([^']+)'", work, s, count=1)
    old = "$dilc = Join-Path $root 'build\\dilc-host\\dilc.exe'"
    assert s.count(old) == 1, p
    s = s.replace(old, "$dilc = if ($DilcExe) { $DilcExe } else { Join-Path $root 'build\\dilc-host\\dilc.exe' }")
    # Never build the shared dilc when one was handed in.
    s = s.replace('if (-not $NoBuildDilc) {', 'if (-not $NoBuildDilc -and -not $DilcExe) {')
    s = s.replace('if (-not (Test-Path $dilc)) {', 'if (-not $DilcExe -and -not (Test-Path $dilc)) {')
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('ok', p, n)
