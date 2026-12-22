"""v9 stage 5, slice C: dil_pathview.cpp in the app's, the preview's and the v9
test scripts' runtime lists (with dil_shape.cpp, which builds its path)."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/CMakeLists.txt')
c.rep('''              "${DIL_ROOT}/runtime/dil_view.cpp")''', '''              "${DIL_ROOT}/runtime/dil_view.cpp"
              "${DIL_ROOT}/runtime/dil_pathview.cpp")''')
c.save()

p = Patch('dil/preview/CMakeLists.txt')
p.rep('''    "${DIL_DIR}/runtime/dil_view.cpp"             # v9: ListView''', '''    "${DIL_DIR}/runtime/dil_view.cpp"             # v9: ListView
    "${DIL_DIR}/runtime/dil_pathview.cpp"         # v9: PathView''')
p.save()

for f in ('tests/runtime-models-views/runtime-test.ps1', 'tests/runtime-models-views/screen-test.ps1'):
    t = Patch(f)
    t.rep("""'dil_loader', 'dil_created', 'dil_view') |""", """'dil_loader', 'dil_created', 'dil_view', 'dil_shape', 'dil_pathview') |""")
    t.save()
print('ok')
