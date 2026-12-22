"""v9 stage 5, slice E runtime fix: visible_under recursed with a reference into
the vector it was growing; a reallocation would leave it dangling. The path is
copied before the push."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/runtime/dil_tree.cpp')
c.rep(r'''    for (int i = 0; i < n; ++i)
    {
        Flat f;
        f.path = node;
        f.path.push_back(i);
        out.push_back(f);
        if (open_.count(f.path))
            visible_under(out.back().path, out);
    }''', r'''    for (int i = 0; i < n; ++i)
    {
        // A copy: `out` grows below, and `node` may be one of its rows.
        TreePath path = node;
        path.push_back(i);
        Flat f;
        f.path = path;
        out.push_back(std::move(f));
        if (open_.count(path))
            visible_under(path, out);
    }''')
c.save()
print('ok')
