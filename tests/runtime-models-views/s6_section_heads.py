"""v9 stage 6: a ListView's section labels follow their rows through inserts,
removals and moves, as copies do, instead of all being dropped and made again
after every change. The next placement still decides, row by row in the window,
whether a label stays, takes a new text or goes."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

c = Patch('dil/runtime/dil_view.cpp')
c.rep(r'''        if (!heads_.empty())
        {
            // Which rows start a section may have changed with the rows.
            for (Head& hd : heads_)
                if (delegate.drop_section)
                    delegate.drop_section(delegate.scope, hd.copy);
            heads_.clear();
        }''', r'''        // Labels go with their rows; the next placement decides whether each
        // still starts a section, and with which text.
        shift_heads(op);''')
c.rep(r'''void ListView::drop_heads()''', r'''void ListView::shift_heads(const ModelOp& op)
{
    const int k = op.last - op.first + 1;
    if (heads_.empty() || k <= 0)
        return;
    for (size_t i = heads_.size(); i-- > 0;)
    {
        Head& hd = heads_[i];
        switch (op.kind)
        {
        case ModelOp::Insert:
            if (hd.row >= op.first)
                hd.row += k;
            break;
        case ModelOp::Remove:
            if (hd.row >= op.first && hd.row <= op.last)
            {
                if (delegate.drop_section)
                    delegate.drop_section(delegate.scope, hd.copy);
                heads_.erase(heads_.begin() + (long)i);
            }
            else if (hd.row > op.last)
                hd.row -= k;
            break;
        case ModelOp::Move:
            if (hd.row >= op.first && hd.row <= op.last)
                hd.row = op.to + (hd.row - op.first);
            else
            {
                if (hd.row > op.last)
                    hd.row -= k;
                if (hd.row >= op.to)
                    hd.row += k;
            }
            break;
        default:
            break;
        }
    }
}

void ListView::drop_heads()''')
c.save()

h = Patch('dil/runtime/dil_view.h')
h.rep(r'''    void   drop_heads();''', r'''    void   drop_heads();
    void   shift_heads(const ModelOp& op);''')
h.save()

t = Patch('tests/runtime-models-views/view-runtime-test.cpp')
t.rep(r'''    check(label_at(sc, 288.0f) == "C", "the next section beyond the viewport, at its end: " + label_at(sc, 288.0f));
    same(v.item_at_index(0)->frame.y == 0.0f ? 1 : 0, 1, "no inline labels without InlineLabels");
    g_sections = nullptr;''', r'''    check(label_at(sc, 288.0f) == "C", "the next section beyond the viewport, at its end: " + label_at(sc, 288.0f));
    same(v.item_at_index(0)->frame.y == 0.0f ? 1 : 0, 1, "no inline labels without InlineLabels");

    // v9 stage 6: rows inserted and removed far below the window keep every
    // label that shows; none is made again.
    v.section_labels = dil::ListView::InlineLabels | dil::ListView::CurrentLabelAtStart;
    frame(v);
    const int labels_made = sc.made;
    for (int i = 0; i < 20; ++i)
    {
        s.model.insert(s.model.begin() + 80, 999);
        dil::ModelOp ins;
        ins.kind  = dil::ModelOp::Insert;
        ins.first = 80;
        ins.last  = 80;
        v.model_ops(&ins, 1, (int)s.model.size());
        frame(v);
        s.model.erase(s.model.begin() + 90);
        dil::ModelOp rem;
        rem.kind  = dil::ModelOp::Remove;
        rem.first = 90;
        rem.last  = 90;
        v.model_ops(&rem, 1, (int)s.model.size());
        frame(v);
    }
    same(sc.made, labels_made, "twenty inserts and removals below the window made no label");
    check(label_at(sc, 0.0f) == "A", "the labels still where they were");

    // A row inserted at the top. The section here follows the row's index, so
    // every section now starts a row earlier than the labels, which moved down
    // with their rows: each label in view is replaced, and they end up where
    // the sections start.
    s.model.insert(s.model.begin(), 998);
    dil::ModelOp top;
    top.kind  = dil::ModelOp::Insert;
    top.first = 0;
    top.last  = 0;
    v.model_ops(&top, 1, (int)s.model.size());
    frame(v);
    check(label_at(sc, 0.0f) == "A" && label_at(sc, 162.0f) == "B", "labels where the sections start");
    check(sc.made - labels_made <= 2, "no more labels made than show: " + std::to_string(sc.made - labels_made));
    g_sections = nullptr;''')
t.save()
print('ok')
