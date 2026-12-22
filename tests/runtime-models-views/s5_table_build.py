"""v9 stage 5, slice D: dil_table.cpp in the app's, the preview's and the v9 test
scripts' runtime lists."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/CMakeLists.txt')
c.rep('''              "${DIL_ROOT}/runtime/dil_pathview.cpp")''', '''              "${DIL_ROOT}/runtime/dil_pathview.cpp"
              "${DIL_ROOT}/runtime/dil_table.cpp")''')
c.save()

p = Patch('dil/preview/CMakeLists.txt')
p.rep('''    "${DIL_DIR}/runtime/dil_pathview.cpp"         # v9: PathView''', '''    "${DIL_DIR}/runtime/dil_pathview.cpp"         # v9: PathView
    "${DIL_DIR}/runtime/dil_table.cpp"            # v9: TableView and header views''')
p.save()

for f in ('tests/runtime-models-views/runtime-test.ps1', 'tests/runtime-models-views/screen-test.ps1'):
    t = Patch(f)
    t.rep("""'dil_view', 'dil_shape', 'dil_pathview') |""", """'dil_view', 'dil_shape', 'dil_pathview', 'dil_table') |""")
    t.save()
print('ok')

# The synchronised spacing that followed is in s5_table_sync_spacing.py.
