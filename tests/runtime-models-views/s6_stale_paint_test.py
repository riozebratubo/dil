"""v9 stage 6: the view runtime test removes the rows whose labels show, checks
that no dropped label is left among the view's children, and paints before the
view is ticked -- the order a change made by a timer is applied in."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

t = Patch('tests/runtime-models-views/view-runtime-test.cpp')
t.rep(r'''    check(sc.made - labels_made <= 2, "no more labels made than show: " + std::to_string(sc.made - labels_made));
    g_sections = nullptr;''', r'''    check(sc.made - labels_made <= 2, "no more labels made than show: " + std::to_string(sc.made - labels_made));

    // Rows whose labels show are removed, and the view is painted before it is
    // ticked: no dropped label may still be among its children.
    std::vector<const dil::Item*> shown_labels;
    for (const auto& l : sc.labels)
        shown_labels.push_back(&l->item);
    const int dropped_before = sc.dropped;
    s.model.erase(s.model.begin(), s.model.begin() + 10);
    dil::ModelOp gone;
    gone.kind  = dil::ModelOp::Remove;
    gone.first = 0;
    gone.last  = 9;
    v.model_ops(&gone, 1, (int)s.model.size());
    check(sc.dropped > dropped_before, "the removed rows' labels were dropped");
    int dangling = 0;
    for (const dil::Item* it : v.children)
    {
        bool alive = false;
        for (const auto& l : sc.labels)
            alive = alive || &l->item == it;
        bool was_label = false;
        for (const dil::Item* p : shown_labels)
            was_label = was_label || p == it;
        if (was_label && !alive)
            ++dangling;
    }
    same(dangling, 0, "no dropped label left among the children");
    {
        g_now += kDt;
        dil::set_frame_time(kDt, g_now);
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f);
        v.render(f.ctx);   // painted before any tick: placed first
        dil::end(f);
    }
    same((long)v.item_at_index(0)->frame.y, 12, "painted where the rows are now");
    g_sections = nullptr;''')
t.save()
print('ok')
