"""v9 stage 5 fix, found in stage 6: a TreeView over a DIL list compiled its
model's statement as two statements after one `if`, so the rows were started
again in every flush of every frame -- hidden while every change laid the whole
screen out again. The two are one block now."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''                if (sf.sf_list)   // the list itself, read again whenever it changes
                    return v + "src_.set(&" + ex(*a->value, member) + "); " + v + ".set_source(&" + v + "src_);";''', r'''                if (sf.sf_list)   // the list itself, read again whenever it changes
                    return "{ " + v + "src_.set(&" + ex(*a->value, member) + "); " + v + ".set_source(&" + v +
                           "src_); }";''')
e.save()
print('ok')
