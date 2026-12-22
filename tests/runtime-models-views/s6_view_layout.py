"""v9 stage 6: a change to a view's rows lays out the view, not the screen.

Measured in the preview on the "v9 scale" page: every frame in which a row was
inserted or removed ran the whole screen's layout -- 4,800 measures, and up to
three passes -- because (1) a view block's count slot was a geometry slot, as a
block written in a layout's children needs, and (2) a view's copy whose text
changed with its new index reported "needs layout" to the component. A view
places its copies itself: its count is not the screen's geometry, and a copy
that needs layout makes its view place its content again, in this frame's
tick."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''            Slot cnt;
            cnt.index    = (int)info.slots.size();
            cnt.is_count = true;
            cnt.geometry = true;''', r'''            Slot cnt;
            cnt.index    = (int)info.slots.size();
            cnt.is_count = true;
            // A view places its copies and its section labels itself: how many
            // there are is not the screen's geometry.
            cnt.geometry = !rep->in_view && !rep->view_section;''')
s.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''    // A repeated block's copies. Each is an object of its own holding that''', r'''    // Each block's copies flushed. A copy that needs layout needs its screen
    // laid out again -- unless a view holds it, which places it: then the view
    // places its content again, in this frame's tick.
    void each_copy_flush(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {
            o << "    for (auto* r_ : " << rep_vec(*rep) << ")\n        if (r_->dil_flush_(c, level))\n";
            if ((rep->in_view || rep->view_section) && rep->parent)
                o << "            " << rep->parent->var << ".copies_changed();\n";
            else
                o << "            need_ = true;\n";
        }
    }

    // A repeated block's copies. Each is an object of its own holding that''')
e.rep(r'''        each_copy(o, info, nullptr, "if (r_->dil_flush_(c, level))\n            need_ = true;");''', r'''        each_copy_flush(o, info, nullptr);''')
e.rep(r'''        each_copy(o, info, rep, "if (r_->dil_flush_(c, level))\n            need_ = true;");''', r'''        each_copy_flush(o, info, rep);''')
e.save()

# ---- the views --------------------------------------------------------------
v = Patch('dil/runtime/dil_view.h')
v.rep(r'''    // Runs ListView.onAdd and onRemove for what the last recompute changed.''', r'''    // A copy's own content changed size or place: the rows are placed again in
    // the next tick, without the screen being laid out.
    void copies_changed()
    {
        stale_ = true;
        want_next_frame();
    }

    // Runs ListView.onAdd and onRemove for what the last recompute changed.''')
v.save()

p = Patch('dil/runtime/dil_pathview.h')
p.rep(r'''    // ---- the model -----------------------------------------------------------------
    void model_ops(const ModelOp* ops, size_t n, int now);''', r'''    // A copy's own content changed: placed again in the next tick.
    void copies_changed()
    {
        stale_ = true;
        want_next_frame();
    }

    // ---- the model -----------------------------------------------------------------
    void model_ops(const ModelOp* ops, size_t n, int now);''')
p.save()

t = Patch('dil/runtime/dil_table.h')
t.rep(r'''    // Asks the providers again and measures the cells in view again.
    void force_layout();''', r'''    // Asks the providers again and measures the cells in view again.
    void force_layout();

    // A cell's own content changed: the cells are placed again in the next
    // tick, keeping the sizes they have.
    void copies_changed()
    {
        stale_ = true;
        want_next_frame();
    }''')
t.save()
print('ok')
