# 2026-09-23 DIL review fixes: takes the write coalescing back out of
# dil_settings.cpp (platform-test's "written through" contract), keeping the
# atomic rename and the .new recovery. Line endings kept as they are.
p = 'dil/runtime/dil_settings.cpp'
s = open(p, 'rb').read().decode('utf-8')
nl = '\r\n' if '\r\n' in s else '\n'
s = s.replace('\r\n', '\n')

def cut(start, end_marker, keep_end=True):
    global s
    a = s.index(start)
    b = s.index(end_marker, a)
    s = s[:a] + (s[b:] if keep_end else s[b + len(end_marker):])

s = s.replace('#include <chrono>\n', '')
cut('// dil.h\'s, declared here', 'namespace settings {')
cut('// A write-through store rewrites the whole file', 'struct Entry')
cut('// The frame task a burst leaves behind', 'void store(')
old_tail = s[s.index('    g_dirty = true;\n    if (!g_autoflush)'):]
old_tail = old_tail[:old_tail.index('}\n') + 2]
s = s.replace(old_tail, '    g_dirty = true;\n    if (g_autoflush)\n        flush();\n}\n')
# no fsync: see the comment it leaves
a = s.index('    // On the disk, not just handed to the kernel')
b = s.index('    ok = fclose(f) == 0 && ok;\n')
s = s[:a] + ('    // Handed to the kernel whole before the rename: what a kill needs. Not\n'
             '    // fsync()ed -- a persisted slider writes on every frame it moves, and a\n'
             '    // sync each time would stall them; losing power mid-write is the one\n'
             '    // case left, and it leaves the old file.\n'
             '    bool ok = fflush(f) == 0;\n') + s[b:]
s = s.replace('    g_dirty      = false;\n    g_loaded     = true;\n    g_last_write = now_seconds();\n',
              '    g_dirty  = false;\n    g_loaded = true;\n')
open(p, 'wb').write(s.replace('\n', nl).encode('utf-8'))
