"""v9 stage 3, B3: a property of this component's own types -- an inline
Component's, or the component's own -- is only known to be computed once every
binding is checked, so given or assigned through a handle it is checked then."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''    std::vector<std::pair<Stmt*, PropDecl*>> assigned_;   // checked once `derived` is known
''', r'''    std::vector<std::pair<Stmt*, PropDecl*>> assigned_;   // checked once `derived` is known
    std::vector<std::pair<Loc, const PropDecl*>> given_;  // v9: create() and handle writes, the same
''')
s.rep(r'''        assigned_.clear();
        fns_.clear();''', r'''        assigned_.clear();
        given_.clear();
        fns_.clear();''')
s.rep(r'''                else if (p->derived || (blk && p->init))
                    d_.error(lit.a[i]->loc, "'" + n + "' is computed inside " + type + ", so it "
                                            "cannot be given a value");''', r'''                else if (p->derived)
                    d_.error(lit.a[i]->loc, "'" + n + "' is computed inside " + type + ", so it "
                                            "cannot be given a value");
                else if (blk || made == current_comp_)
                    given_.push_back({ lit.a[i]->loc, p });   // not known yet''')
s.rep(r'''        s.tgt  = Target::HandleProp;
        s.prop = const_cast<PropDecl*>(p);
        wrote(env, "assigns '" + t.text + "' through a handle");''', r'''        s.tgt  = Target::HandleProp;
        s.prop = const_cast<PropDecl*>(p);
        if (ht.tmpl || ht.comp == current_comp_)
            given_.push_back({ t.loc, p });   // whether it is computed is not known yet
        wrote(env, "assigns '" + t.text + "' through a handle");''')
s.rep(r'''        for (const auto& sp : assigned_)
            if (info.slots[(size_t)sp.second->slot].derived)
                d_.error(sp.first->loc, "'" + sp.second->name + "' is computed from other "
                                        "values and cannot be assigned");''', r'''        for (const auto& sp : assigned_)
            if (info.slots[(size_t)sp.second->slot].derived)
                d_.error(sp.first->loc, "'" + sp.second->name + "' is computed from other "
                                        "values and cannot be assigned");
        for (const auto& g : given_)
            if (g.second->derived)
                d_.error(g.first, "'" + g.second->name + "' is computed from other values, so it "
                                  "cannot be given a value through a handle");''')
s.save()
print('ok')
