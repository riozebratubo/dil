"""Repairs a C string block whose `\\n` escapes became real newlines: every
`    "text` line followed by a line holding only `"` is joined back into
`    "text\\n"`. Only between the two marker lines given.

    python tests/lang-gfx/patches/fix_escapes.py FILE START_MARKER END_MARKER
"""
import pathlib
import re
import sys

p = pathlib.Path(sys.argv[1])
start, end = sys.argv[2], sys.argv[3]
s = p.read_bytes().decode('utf-8')
i = s.index(start)
j = s.index(end, i)
block = s[i:j]
fixed = re.sub(r'(\n[ \t]*"[^"\n]*)\r?\n"', lambda m: m.group(1) + '\\n"', block)
s = s[:i] + fixed + s[j:]
p.write_bytes(s.encode('utf-8'))
print('fixed', block.count('\n') - fixed.count('\n'), 'line breaks')
