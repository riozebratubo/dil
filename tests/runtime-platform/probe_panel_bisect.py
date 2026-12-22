# Temporary: lets PROBE_NOSLOTS / PROBE_NOACCESS empty the panel's slot and
# accessibility lists, to see which one makes MainScreen's first panel frame
# take ~15 s. Run with --undo to take it out again.
import sys

p = 'dil/preview/dil_preview.cpp'
s = open(p, encoding='utf-8').read()
pairs = [
    ("        for (int i = 0; i < t->slot_count; ++i)\n        {\n            SlotRow r;\n",
     "        for (int i = 0; i < (getenv(\"PROBE_NOSLOTS\") ? 0 : t->slot_count); ++i)   // PROBE\n        {\n            SlotRow r;\n"),
]
for a, b in pairs:
    if '--undo' in sys.argv:
        a, b = b, a
    assert s.count(a) == 1, a[:60]
    s = s.replace(a, b)
open(p, 'w', encoding='utf-8').write(s)
print('ok')
