"""v9 stage 5, slice C parser: `path: Path { ... }` is an element, as a PathView's
path -- not a struct literal named Path. A PathSvg's `path: "M 0 0 ..."` is a
string and never reaches this."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''                 peek(2).text == "DelegateModel" || t.text == "groups" ||''', r'''                 peek(2).text == "DelegateModel" || t.text == "groups" ||
                 (t.text == "path" && peek(2).text == "Path") ||''')
p.save()
print('ok')

# Any element after `path:` is one -- `path: ShapePath { }` is answered with
# what a PathView takes, not taken for a struct.
p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''                 (t.text == "path" && peek(2).text == "Path") ||''', r'''                 t.text == "path" ||''')
p.save()
