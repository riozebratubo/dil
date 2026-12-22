"""v9 stage 5, slice E: a TreeView's column messages name a TreeView."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

s = Patch('dil/compiler/dil_sema.cpp')
s.rep('''                    d_.error(e->loc, "a TableView over rows of " + rt.name + " names the fields its columns "''', '''                    d_.error(e->loc, "a " + e->kind + " over rows of " + rt.name + " names the fields its columns "''')
s.rep('''                    d_.error(e->table_columns_loc, "a TableView needs at least one column");''', '''                    d_.error(e->table_columns_loc, "a " + e->kind + " needs at least one column");''')
s.save()
print('ok')
