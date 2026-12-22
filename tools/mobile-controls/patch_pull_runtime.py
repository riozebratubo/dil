"""Pull to refresh in the runtime Flickable.

    python tools/mobile-controls/patch_pull_runtime.py

Adds the pull's drag share, settling, painting and release to
dil/runtime/dil_flick.cpp (the declarations went into dil_flick.h by hand).
Each edit must match once; run once.
"""
import pathlib

ROOT = pathlib.Path(__file__).resolve().parents[2]


def edit(p, pairs):
    path = ROOT / p
    s = path.read_text(encoding="utf-8")
    nl = "\r\n" if "\r\n" in s else "\n"
    for a, b in pairs:
        a = a.replace("\n", nl)
        b = b.replace("\n", nl)
        assert s.count(a) == 1, (p, a[:80])
        s = s.replace(a, b)
    path.write_bytes(s.encode("utf-8"))


PULL_IMPL = (ROOT / "tools/mobile-controls/pull_impl.cpp.txt").read_text(encoding="utf-8")

edit("dil/runtime/dil_flick.cpp", [
    ("""void Flickable::drag_by(const Ctx& c, Motion& m, float delta, float max)
{""", PULL_IMPL + """
void Flickable::drag_by(const Ctx& c, Motion& m, float delta, float max)
{
    if (pull_refresh && &m == &v_ && pull_drag(c, delta, max))
        return;"""),
    ("""    const float was_x = h_.pos, was_y = v_.pos;
    step(c, h_, max_x(), can_flick_h());
    step(c, v_, max_y(), can_flick_v());""", """    const float was_x = h_.pos, was_y = v_.pos;
    const bool  held  = pull_tick(c);
    step(c, h_, max_x(), can_flick_h());
    if (!held)
        step(c, v_, max_y(), can_flick_v());"""),
    ("""    paint_children(c, children);
    if (has_view_clip_rect)
        c.dl->pop_clip();
    if (clip)
        c.dl->pop_clip();
""", """    paint_children(c, children);
    if (has_view_clip_rect)
        c.dl->pop_clip();
    if (clip)
        c.dl->pop_clip();
    if (pull_refresh && pull_paints)
        pull_paint(c);
"""),
    ("""        const bool across_now = fabsf(dx) > fabsf(dy);
        if ((!f_.allows_drag_over() || (f_.nested_hand_off && f_.ancestor_scrolls(!across_now))) &&
            p.exclusive != this)""", """        const bool across_now = fabsf(dx) > fabsf(dy);
        // A pull to refresh at the top is this view's even where it stops at
        // its bounds.
        const bool pull_ok = f_.pull_refresh && !across_now && dy > 0.0f && f_.v_.pos <= 0.0f;
        if ((!f_.allows_drag_over() || (f_.nested_hand_off && f_.ancestor_scrolls(!across_now))) &&
            p.exclusive != this && !pull_ok)"""),
    ("""    if (dragging_ && p.exclusive == this)
    {
        const auto throw_axis""", """    // Let go past the pull's threshold: a refresh is asked for. A pull let go
    // throws nothing.
    bool pulled = false;
    if (dragging_ && p.exclusive == this && f_.pull_refresh && f_.pull_ > 0.5f)
    {
        pulled = true;
        pull::Look l;
        pull::look(l);
        const float dp = c.scale > 0.0f ? c.scale : 1.0f;
        if (f_.pull_ >= l.threshold * dp && !f_.refreshing)
        {
            ++f_.refresh_count_;
            f_.pull_pending_ = true;
            f_.pull_wait_    = 0.0f;
            f_.serial_       = next_serial(f_.serial_);
        }
        f_.v_.vel = 0.0f;
        f_.want_next_frame();
    }
    if (dragging_ && p.exclusive == this && !pulled)
    {
        const auto throw_axis"""),
])
print("patched")
