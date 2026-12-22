# add_dilc_param.py's param() regex ate the blank line after param(...): put it back.
files = [
    'tests/qry-core/qry-error-test.ps1', 'tests/qry-core/qry-element-error-test.ps1',
    'tests/qry-legacy/legacy-error-test.ps1', 'tests/qry-legacy/legacy-dtest.ps1',
    'tests/qry-core/qry-unit-dtest.ps1', 'tests/qry-core/qry-gen-dtest.ps1', 'tests/qry-core/qry-map-dtest.ps1',
    'tests/qry-core/qry-g2-dtest.ps1', 'tests/qry-core/qry-async-dtest.ps1', 'tests/qry-core/qry-element-dtest.ps1',
]
for p in files:
    s = open(p, encoding='utf-8').read()
    old = "[string] $WorkDir = '')\n"
    i = s.find(old)
    assert i >= 0, p
    j = i + len(old)
    if s[j] != '\n':
        s = s[:j] + '\n' + s[j:]
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('ok', p)
