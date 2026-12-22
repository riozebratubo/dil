"""adds new runtime/render sources to every hand-written source list.

The device-test scripts (tools/**/*-dtest.sh) list DIL's sources one per line
as `    @root/dil/render/dil_path.cpp \\`. This inserts lines after an anchor
source in each file that has it and does not already list the new ones.

    python tests/lang-gfx/add-sources.py ANCHOR NEW [NEW ...]

e.g.
    python tests/lang-gfx/add-sources.py render/dil_path.cpp render/dil_path_split.cpp
"""
import pathlib
import sys

root = pathlib.Path(__file__).resolve().parents[2]
anchor = sys.argv[1]
new = sys.argv[2:]

changed = 0
for p in list(root.joinpath('tools').rglob('*.sh')):
    s = p.read_bytes().decode('utf-8')
    nl = '\r\n' if '\r\n' in s else '\n'
    line = '    @root/dil/' + anchor + ' \\' + nl
    if line not in s:
        continue
    add = ''.join('    @root/dil/' + n + ' \\' + nl for n in new if ('/dil/' + n) not in s)
    if not add:
        continue
    s = s.replace(line, line + add, 1)
    p.write_bytes(s.encode('utf-8'))
    changed += 1
print('updated', changed, 'files')
