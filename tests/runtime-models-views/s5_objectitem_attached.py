"""v9 stage 5, slice F: an ObjectModel's item is marked attached so no container
lays it out, and the check of attached elements lets it be what it is -- an
element like any other, holding what it holds."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''            else if (e->attached_as == "pathMark")
            {
                if (!e->children.empty())
                    d_.error(e->children[0]->loc, "a " + e->kind + " holds no elements");
            }''', r'''            else if (e->attached_as == "pathMark")
            {
                if (!e->children.empty())
                    d_.error(e->children[0]->loc, "a " + e->kind + " holds no elements");
            }
            else if (e->attached_as == "objectItem")
            {
                // An ObjectModel's item: an element like any other, which the
                // view over the model places.
            }''')
s.save()
print('ok')
