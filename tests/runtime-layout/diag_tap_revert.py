# Reverts tests/runtime-layout/diag_tap.py: removes the temporary DIAG-TAP logging.
import io, re
p = 'src/main.cpp'
s = io.open(p, encoding='utf-8').read()
start = s.index('    {   // DIAG-TAP (temporary)')
end = s.index('    g_dil.build(f.ctx);', start)
s = s[:start] + s[end:]
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('reverted DIAG-TAP')
