"""Writes build\\fix1019-s3\\build.bat from build\\p2fix-sema\\build.bat (s3 fix round):
own output dir, plus /Zi /DEBUG so cdb can sample stacks for the perf work.

Also writes build\\fix1019-s3\\quick.bat: `quick.bat file1.cpp file2.cpp ...` compiles
only those sources (/c) and links every .obj already in the directory -- for when
another agent's half-made edit in a file this area does not own breaks the full build.
"""
src = r'build\p2fix-sema\build.bat'
dst = r'build\fix1019-s3\build.bat'
quick = r'build\fix1019-s3\quick.bat'
s = open(src).read()
s = s.replace('p2fix-sema', 'fix1019-s3')
s = s.replace('/Od /MP', r'/Od /Zi /FS /Fdbuild\fix1019-s3\dilc_cl.pdb /MP')
s = s.replace('/INCREMENTAL:NO', '/INCREMENTAL:NO /DEBUG')
open(dst, 'w').write(s)

lines = s.splitlines()
cl = [l for l in lines if l.startswith('cl ')][0]
toks = cl.split(' ')
flags = [t for t in toks[1:] if t.startswith('/') and not t.startswith('/Fe') and t != '/link'
         and not t.startswith('/INCREMENTAL') and t != '/DEBUG']
out = r'build\fix1019-s3'
q = [lines[0], lines[1],
     'cl /c ' + ' '.join(flags) + r' %*',
     'if errorlevel 1 exit /b 1',
     r'link /nologo /INCREMENTAL:NO /DEBUG /OUT:' + out + r'\dilc.exe ' + out + r'\*.obj '
     r'build\dilc-host\sqlite3.obj build\dilc-host\sqlite322.obj '
     r'build\dilc-host\dilc_sqlite_bundled.obj']
open(quick, 'w').write('\r\n'.join(q) + '\r\n')
