r"""Makes build\fix1019-tooling\build.bat from build\p2fix-sema\build.bat,
with the manifest embedded (T-14)."""
import sys
src = open(r'build\p2fix-sema\build.bat').read()
s = src.replace('build\\p2fix-sema\\', 'build\\fix1019-tooling\\')
s = s.replace('/INCREMENTAL:NO',
              '/INCREMENTAL:NO /MANIFEST:EMBED /MANIFESTINPUT:dil\\compiler\\dilc.manifest')
open(r'build\fix1019-tooling\build.bat', 'w').write(s)
