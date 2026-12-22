# tests/runtime-input/cases.ps1 began as a copy of v5's; point its paths and help at v6.
#
#   python tests/runtime-input/fix_cases_paths.py
import io

p = 'tests/runtime-input/cases.ps1'
s = io.open(p, encoding='utf-8').read()
s = s.replace('tools\\dil-v5\\', 'tools\\dil-v6\\')
s = s.replace('build\\dil-v5-cases', 'build\\dil-v6-cases')
s = s.replace('-Filter anchor', '-Filter enabled')
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('\n'.join(l for l in s.splitlines() if 'v5' in l or 'v6' in l))
