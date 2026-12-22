"""adds runtime translation units to the Windows dtest scripts'
basename lists (`$runtime = @('dil', ..., 'dil_shape', ...)`), after an anchor
name, where they are not listed yet.

    python tests/lang-gfx/add-sources-ps1.py dil_shape dil_shader_effect dil_effects dil_perspective
"""
import pathlib
import sys

root = pathlib.Path(__file__).resolve().parents[2]
anchor = sys.argv[1]
new = sys.argv[2:]
changed = 0
for p in root.joinpath('tools').rglob('*.ps1'):
    s = p.read_bytes().decode('utf-8', errors='surrogateescape')
    key = "'" + anchor + "'"
    if key not in s:
        continue
    add = [n for n in new if "'" + n + "'" not in s]
    if not add:
        continue
    s = s.replace(key, key + ''.join(", '" + n + "'" for n in add), 1)
    p.write_bytes(s.encode('utf-8', errors='surrogateescape'))
    changed += 1
print('updated', changed, 'files')
