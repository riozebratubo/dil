"""v9 stage 5, slice E: a TreeView is a table with columns of its own, not a header
view -- where the compiler asked "is it a TableView", it asks "is it a table
that is not a header" now. A table<T> stays a TableView's alone."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''            if (e->instance_of || e->kind != "TableView")
                continue;''', r'''            if (e->instance_of || (e->kind != "TableView" && e->kind != "TreeView"))
                continue;''')
s.rep(r'''        const bool header = e.kind != "TableView";''', r'''        const bool header = e.kind == "HorizontalHeaderView" || e.kind == "VerticalHeaderView";''')
s.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''                       (blk.parent && blk.parent->kind != "TableView" ? " + 1" : "") + ")";''', r'''                       (blk.parent && (blk.parent->kind == "HorizontalHeaderView" ||
                                       blk.parent->kind == "VerticalHeaderView") ? " + 1" : "") + ")";''')
e.rep(r'''            : view.kind == "TableView"''', r'''            : (view.kind == "TableView" || view.kind == "TreeView")''')
e.save()
print('ok')
