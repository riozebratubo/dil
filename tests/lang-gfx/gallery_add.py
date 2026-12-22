"""Appends a section to samples/gfx/gfx.dil, inside the page Column, before the
marker line `            // ---- (more sections go here) ----` (added on first use).

    python tests/lang-gfx/gallery_add.py SECTION_FILE
"""
import pathlib
import sys

root = pathlib.Path(__file__).resolve().parents[2]
p = root / 'samples' / 'gfx' / 'gfx.dil'
marker = '            // ---- (more sections go here) ----\n'
s = p.read_text(encoding='utf-8')
if marker not in s:
    # The page Column closes three levels from the end: Column, Flickable, root.
    tail = '        }\n    }\n}\n'
    assert s.endswith(tail), repr(s[-60:])
    s = s[: -len(tail)] + '\n' + marker + tail
section = pathlib.Path(sys.argv[1]).read_text(encoding='utf-8')
if not section.endswith('\n'):
    section += '\n'
s = s.replace(marker, section + '\n' + marker)
p.write_text(s, encoding='utf-8', newline='\n')
print('ok')
