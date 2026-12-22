"""v9 stage 5, slice D: sections are a ListView's; a PathView and a table say they
have none."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''                if (e.kind == "PathView")
                    d_.error(sa.loc, "a PathView has no sections");''', r'''                if (!view_kind(e.kind))
                    d_.error(sa.loc, "a " + e.kind + " has no sections");''')
s.save()
print('ok')
