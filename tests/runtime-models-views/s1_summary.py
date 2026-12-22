import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/compiler/dil_sema.cpp')
p.rep(r'''            c.has_scroll = c.has_scroll || s.is_scroll || s.is_enabled || s.is_poll;''',
      r'''            c.has_scroll = c.has_scroll || s.is_scroll || s.is_enabled || s.is_poll ||
                           (s.is_model_rev && s.prop);''')
p.save()
