"""The legacy schema work mutation check: moves an app's file's `ensure column
profile_version.energy` from migration 4 to migration 2 (where a file stamped
2 or 3 never meets it). dilc cannot tell -- the chain still adds the column --
so the old-file fixtures in tst_database.cpp must catch it.
usage: python mutate_energy.py an app   (restore the file after)"""
import sys

p = sys.argv[1]
s = open(p, encoding='utf-8', newline='').read()
line = '        ensure column profile_version.energy "REAL DEFAULT 0"'
nl = '\r\n' if '\r\n' in s else '\n'
assert line + nl in s
s = s.replace(line + nl, '', 1)
anchor = '        ensure column profile_version.comments "TEXT"' + nl
assert anchor in s
s = s.replace(anchor, anchor + line + nl, 1)
open(p, 'w', encoding='utf-8', newline='').write(s)
print('mutated')
