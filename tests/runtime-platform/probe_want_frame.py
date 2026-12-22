# Temporary: makes dil::want_next_frame() record where it was called from, so
# a screen that never goes idle can say which code keeps asking. Prints each
# site once per run, to stderr. --undo takes it out again.
import sys

H = 'dil/runtime/dil.h'
C = 'dil/runtime/dil.cpp'

MARK_H = """
// PROBE (v11 stage 4): who asks for frames.
void want_next_frame_at(const char* file, int line);
#define want_next_frame() want_next_frame_at(__FILE__, __LINE__)
"""
MARK_C = """
// PROBE
void want_next_frame_at(const char* file, int line)
{
    static const char* seen[64];
    static int         lines[64];
    static int         n = 0;
    bool known = false;
    for (int i = 0; i < n; ++i)
        if (lines[i] == line && seen[i] == file)
            known = true;
    if (!known && n < 64)
    {
        seen[n] = file;
        lines[n] = line;
        ++n;
        fprintf(stderr, "PROBE want_next_frame from %s:%d\\n", file, line);
    }
    want_next_frame();
}
"""

h = open(H, encoding='utf-8').read()
c = open(C, encoding='utf-8').read()
anchor_h = "void       want_frame_at(double time);\n"
anchor_c = "void want_next_frame() { g_wants.next = true; }\n"
if '--undo' in sys.argv:
    h = h.replace(MARK_H, '')
    c = c.replace(MARK_C, '')
    c = c.replace('#include <stdio.h>   // PROBE\n', '')
else:
    assert h.count(anchor_h) == 1 and c.count(anchor_c) == 1
    h = h.replace(anchor_h, anchor_h + MARK_H, 1)
    c = c.replace(anchor_c, anchor_c + MARK_C, 1)
    c = c.replace('#include "dil/runtime/dil.h"\n', '#include "dil/runtime/dil.h"\n#include <stdio.h>   // PROBE\n', 1)
open(H, 'w', encoding='utf-8').write(h)
open(C, 'w', encoding='utf-8').write(c)
print('ok')
