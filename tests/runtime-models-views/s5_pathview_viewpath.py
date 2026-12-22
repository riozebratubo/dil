"""v9 stage 5, slice C runtime: a PathView's path as an object of its own,
dil::ViewPath -- what `path: Path { }` compiles to, so its startX and startY
are bindings on it -- instead of fields of the view."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil_pathview.h')
h.rep(r'''// A PathAttribute or a PathPercent, applying where the path has got to when it
// is written.
struct PathMark
{
    int   attribute = -1;   // which of the view's attributes; -1 for a PathPercent
    float value     = 0.0f;
};
''', r'''// A PathAttribute or a PathPercent, applying where the path has got to when it
// is written.
struct PathMark
{
    int   attribute = -1;   // which of the view's attributes; -1 for a PathPercent
    float value     = 0.0f;
};

// `path: Path { startX; startY; PathLine { } PathAttribute { } ... }`: where it
// starts, in px from the view's top-left, and its elements and marks in the
// order written. The constructor adds them; bindings write into each.
struct ViewPath
{
    struct Entry
    {
        PathStep* step = nullptr;
        PathMark* mark = nullptr;
    };

    float start_x = 0.0f, start_y = 0.0f;
    int   attribute_count = 0;   // how many names the PathAttributes use
    std::vector<Entry> entries;

    void add_step(PathStep* s)
    {
        Entry e;
        e.step = s;
        entries.push_back(e);
    }
    void add_mark(PathMark* m)
    {
        Entry e;
        e.mark = m;
        entries.push_back(e);
    }
};
''')
h.rep(r'''    // ---- the path ----------------------------------------------------------------
    //
    // Written once by the constructor, in the order the .dil has them; bindings
    // write into the steps and marks themselves.
    float start_x = 0.0f, start_y = 0.0f;
    void  add_step(PathStep* s);
    void  add_mark(PathMark* m);
    int   attribute_count = 0;
''', r'''    // ---- the path ----------------------------------------------------------------
    ViewPath* path = nullptr;
''')
h.rep(r'''private:
    struct Entry
    {
        PathStep* step = nullptr;
        PathMark* mark = nullptr;
    };

''', r'''private:
''')
h.rep(r'''    std::vector<Entry>     entries_;
    std::vector<PathStep>  built_steps_;''', r'''    std::vector<PathStep>  built_steps_;''')
h.rep(r'''    bool   placed_once_     = false;''', r'''    bool   placed_once_     = false;
    bool   built_once_      = false;''')
h.rep(r'''    bool  build_path(const Ctx& c);''', r'''    bool  build_path(const Ctx& c);
    bool  path_changed(const Ctx& c) const;''')
h.save()

c = Patch('dil/runtime/dil_pathview.cpp')
c.rep(r'''void PathView::add_step(PathStep* s)
{
    Entry e;
    e.step = s;
    entries_.push_back(e);
}

void PathView::add_mark(PathMark* m)
{
    Entry e;
    e.mark = m;
    entries_.push_back(e);
}

''', '')
c.rep(r'''// Rebuilt when anything it was made from changed; says whether it was.
bool PathView::build_path(const Ctx& c)
{
    size_t steps = 0, marks = 0;
    for (const Entry& e : entries_)
        (e.step ? steps : marks) += 1;
    bool same = built_scale_ == c.scale && built_start_x_ == start_x && built_start_y_ == start_y &&
                built_steps_.size() == steps && built_marks_.size() == marks;
    if (same)
    {
        size_t si = 0, mi = 0;
        for (const Entry& e : entries_)
        {
            if (e.step)
                same = same && same_path_step(*e.step, built_steps_[si++]);
            else
                same = same && e.mark->value == built_marks_[mi++];
        }
    }
    if (same)
        return false;

    built_scale_   = c.scale;
    built_start_x_ = start_x;
    built_start_y_ = start_y;''', r'''// Whether anything the path was built from is different now.
bool PathView::path_changed(const Ctx& c) const
{
    if (!built_once_)
        return true;
    static const ViewPath none;
    const ViewPath& vp = path ? *path : none;
    if (built_scale_ != c.scale || built_start_x_ != vp.start_x || built_start_y_ != vp.start_y)
        return true;
    size_t si = 0, mi = 0;
    for (const ViewPath::Entry& e : vp.entries)
    {
        if (e.step ? si >= built_steps_.size() : mi >= built_marks_.size())
            return true;
        if (e.step ? !same_path_step(*e.step, built_steps_[si++]) : e.mark->value != built_marks_[mi++])
            return true;
    }
    return si != built_steps_.size() || mi != built_marks_.size() ||
           (!points_.empty() && points_[0].values.size() != (size_t)std::max(vp.attribute_count, 0));
}

// Rebuilt when anything it was made from changed; says whether it was.
bool PathView::build_path(const Ctx& c)
{
    if (!path_changed(c))
        return false;
    static const ViewPath none;
    const ViewPath& vp = path ? *path : none;

    built_once_    = true;
    built_scale_   = c.scale;
    built_start_x_ = vp.start_x;
    built_start_y_ = vp.start_y;''')
c.rep(r'''    const size_t k = (size_t)std::max(attribute_count, 0);
    Path path;
    path.set_tolerance(0.25f);
    path.move_to(Vec2(start_x, start_y));''', r'''    const size_t k = (size_t)std::max(vp.attribute_count, 0);
    Path shape;
    shape.set_tolerance(0.25f);
    shape.move_to(Vec2(vp.start_x, vp.start_y));''')
c.rep(r'''    for (const Entry& e : entries_)
    {
        if (e.step)
        {
            built_steps_.push_back(*e.step);
            add_path_step(path, *e.step, c.scale, Vec2());
            Point p;
            p.orig = walk(path, nullptr, nullptr);''', r'''    for (const ViewPath::Entry& e : vp.entries)
    {
        if (e.step)
        {
            built_steps_.push_back(*e.step);
            add_path_step(shape, *e.step, c.scale, Vec2());
            Point p;
            p.orig = walk(shape, nullptr, nullptr);''')
c.rep(r'''    length_ = walk(path, &pts_, &lens_);''', r'''    length_ = walk(shape, &pts_, &lens_);''')
c.rep(r'''    if (pts_.empty())
        return Vec2(start_x, start_y);''', r'''    if (pts_.empty())
        return path ? Vec2(path->start_x, path->start_y) : Vec2();''')
c.rep(r'''    if (k < 0 || k >= attribute_count || points_.empty())
        return 0.0f;''', r'''    if (k < 0 || points_.empty() || (size_t)k >= points_[0].values.size())
        return 0.0f;''')
c.rep(r'''    out.resize((size_t)std::max(attribute_count, 0));
    for (int k = 0; k < attribute_count; ++k)
        out[(size_t)k] = percent >= 0.0f && percent < 1.0f ? attribute_at(k, percent) : 0.0f;''', r'''    const size_t n = points_.empty() ? 0 : points_[0].values.size();
    out.resize(n);
    for (size_t k = 0; k < n; ++k)
        out[k] = percent >= 0.0f && percent < 1.0f ? attribute_at((int)k, percent) : 0.0f;''')
c.rep(r'''    bool again = stale_ || !placed_once_;
    if (!again)
    {
        // A binding moved a point of the path, or the density changed.
        size_t si = 0, mi = 0;
        bool   same = built_scale_ == c.scale && built_start_x_ == start_x && built_start_y_ == start_y;
        for (const Entry& e : entries_)
        {
            if (!same)
                break;
            if (e.step)
                same = si < built_steps_.size() && same_path_step(*e.step, built_steps_[si++]);
            else
                same = mi < built_marks_.size() && e.mark->value == built_marks_[mi++];
        }
        again = !same;
    }
    if (again && (frame.w > 0.0f || frame.h > 0.0f))
        place(c);''', r'''    // Placed again when the rows moved, or a binding moved a point of the path.
    if ((frame.w > 0.0f || frame.h > 0.0f) && (stale_ || !placed_once_ || path_changed(c)))
        place(c);''')
c.save()

t = Patch('tests/runtime-models-views/pathview-runtime-test.cpp')
t.rep(r'''    dil::PathStep  a, b;
    dil::PathMark  at_start, half;

    void onto(dil::PathView& v)
    {
        v.start_x = 0.0f;
        v.start_y = 100.0f;''', r'''    dil::ViewPath  path;
    dil::PathStep  a, b;
    dil::PathMark  at_start, half;

    void onto(dil::PathView& v)
    {
        v.path = &path;
        path.start_x = 0.0f;
        path.start_y = 100.0f;''')
t.rep(r'''        v.attribute_count  = 1;
        v.add_mark(&at_start);
        v.add_step(&a);
        v.add_mark(&half);
        v.add_step(&b);''', r'''        path.attribute_count = 1;
        path.add_mark(&at_start);
        path.add_step(&a);
        path.add_mark(&half);
        path.add_step(&b);''')
t.rep(r'''    dil::PathStep a, b;
    dil::PathMark pct;
    v.start_x = 0.0f;
    v.start_y = 50.0f;''', r'''    dil::ViewPath path;
    dil::PathStep a, b;
    dil::PathMark pct;
    v.path = &path;
    path.start_x = 0.0f;
    path.start_y = 50.0f;''')
t.rep(r'''    v.add_step(&a);
    v.add_mark(&pct);
    v.add_step(&b);''', r'''    path.add_step(&a);
    path.add_mark(&pct);
    path.add_step(&b);''')
t.rep(r'''    dil::PathStep l1, l2, l3, l4;
    v.start_x = 50.0f;
    v.start_y = 50.0f;''', r'''    dil::ViewPath path;
    dil::PathStep l1, l2, l3, l4;
    v.path = &path;
    path.start_x = 50.0f;
    path.start_y = 50.0f;''')
t.rep(r'''    v.add_step(&l1);
    v.add_step(&l2);
    v.add_step(&l3);
    v.add_step(&l4);''', r'''    path.add_step(&l1);
    path.add_step(&l2);
    path.add_step(&l3);
    path.add_step(&l4);''')
t.save()
print('ok')
