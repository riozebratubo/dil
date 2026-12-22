"""v9 stage 5, slice E: dil_tree.cpp in the app's, the preview's and the v9 test
scripts' runtime lists."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/CMakeLists.txt')
c.rep('''              "${DIL_ROOT}/runtime/dil_table.cpp")''', '''              "${DIL_ROOT}/runtime/dil_table.cpp"
              "${DIL_ROOT}/runtime/dil_tree.cpp")''')
c.save()

p = Patch('dil/preview/CMakeLists.txt')
p.rep('''    "${DIL_DIR}/runtime/dil_table.cpp"            # v9: TableView and header views''', '''    "${DIL_DIR}/runtime/dil_table.cpp"            # v9: TableView and header views
    "${DIL_DIR}/runtime/dil_tree.cpp"             # v9: trees, and TreeView's rows''')
p.save()

for f in ('tests/runtime-models-views/runtime-test.ps1', 'tests/runtime-models-views/screen-test.ps1'):
    t = Patch(f)
    t.rep("""'dil_pathview', 'dil_table') |""", """'dil_pathview', 'dil_table', 'dil_tree') |""")
    t.save()
print('ok')
