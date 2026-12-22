"""v9 stage 4, slice B: runtime checks for the current row, keys, highlight,
header and footer, snapping and the highlight range."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

t = Patch('tests/runtime-models-views/view-runtime-test.cpp')
t.rep(r'''    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f);
    v.measure(f.ctx, dil::Constraints{ 0.0f, 200.0f, 0.0f, 300.0f });''', r'''    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f);
    dil::route_input(f.ctx, v);
    v.measure(f.ctx, dil::Constraints{ 0.0f, 200.0f, 0.0f, 300.0f });''')
t.rep(r'''} // namespace

int main()''', r'''void frames(dil::ListView& v, int n)
{
    for (int i = 0; i < n; ++i)
        frame(v);
}

void current_row()
{
    Scope s;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    frame(v);
    same(v.current_index(), 0, "rows and no currentIndex written: the first is current");

    // Rows inserted before it: it follows its row.
    s.model.insert(s.model.begin(), { -1, -2, -3 });
    dil::ModelOp ins;
    ins.kind  = dil::ModelOp::Insert;
    ins.first = 0;
    ins.last  = 2;
    v.model_ops(&ins, 1, (int)s.model.size());
    same(v.current_index(), 3, "the current row moved down with its row");

    // Made current far below: the view glides until it shows, then stops.
    v.set_current_index(60);
    frame(v);
    check(v.content_y() > 0.0f && v.content_y() < 1530.0f, "on its way");
    frames(v, 200);
    same((long)v.content_y(), 1530, "row 60 shows at the bottom: 1830 - 300");
    check(v.copy_at(60) != nullptr, "and has a copy");

    // Keys, with the view focused.
    v.wants_focus = true;
    v.force_active_focus();
    dil::input::key(true, dil::keys::Key_Down, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 61, "Down moves to the next row");
    dil::input::key(true, dil::keys::Key_Up, 0, "", false, g_now);
    dil::input::key(true, dil::keys::Key_Up, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 59, "Up twice");
    v.set_current_index(102);
    frame(v);
    dil::input::key(true, dil::keys::Key_Down, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 102, "the last row stays current without wrapping");
    v.key_navigation_wraps = true;
    dil::input::key(true, dil::keys::Key_Down, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 0, "and wraps when asked");
    frames(v, 200);
    same((long)v.content_y(), 0, "which brings the view back to the top");

    // Written as none, it stays none when rows change.
    v.set_current_index(-1);
    dil::ModelOp more;
    more.kind  = dil::ModelOp::Insert;
    more.first = 0;
    more.last  = 0;
    s.model.insert(s.model.begin(), -9);
    v.model_ops(&more, 1, (int)s.model.size());
    same(v.current_index(), -1, "currentIndex -1 written stays -1");
}

void extras()
{
    Scope s;
    s.model   = model(50);
    s.uniform = true;
    dil::Rectangle head, foot, mark;
    head.h_mode = dil::SizeMode::Affine;
    head.h_off  = 40.0f;
    foot.h_mode = dil::SizeMode::Affine;
    foot.h_off  = 20.0f;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.header       = &head;
    v.footer       = &foot;
    v.highlight    = &mark;
    v.highlight_move_duration = 0;
    v.delegate     = s.hooks(false);
    frame(v);
    same((long)head.frame.y, 0, "the header is first");
    same((long)v.item_at_index(0)->frame.y, 40, "the rows start after it");
    same((long)v.content_size().h, 40 + 1500 + 20, "content is header, rows and footer");
    same((long)mark.frame.y, 40, "the highlight is under the current row");
    same((long)mark.frame.h, 30, "and as tall as it");
    same((long)mark.frame.w, 200, "and as wide");

    v.set_current_index(3);
    frame(v);
    frame(v);
    same((long)mark.frame.y, 130, "the highlight jumps to row 3 with a zero duration");

    // With a velocity, it moves there over frames.
    v.highlight_move_duration = -1;
    v.highlight_move_velocity = 100.0f;
    v.set_current_index(5);
    frame(v);
    check(mark.frame.y > 130.0f && mark.frame.y < 190.0f, "on its way to row 5: " + std::to_string(mark.frame.y));
    frames(v, 100);
    same((long)mark.frame.y, 190, "at row 5");

    // The end: the footer after the last row.
    v.position_view_at_end();
    frame(v);
    same((long)v.content_y(), 1560 - 300, "the end includes the footer");
    same((long)foot.frame.y, 280, "the footer at the bottom");

    // Overlay: pinned to the viewport's edges.
    v.header_positioning = dil::ListView::Overlay;
    v.footer_positioning = dil::ListView::Overlay;
    v.set_content_y(700.0f);
    frame(v);
    same((long)head.frame.y, 0, "an overlay header stays at the top");
    same((long)foot.frame.y, 280, "an overlay footer at the bottom");

    // PullBack: goes as the rows move on, comes back as they move back.
    v.header_positioning = dil::ListView::PullBack;
    v.set_content_y(800.0f);
    frame(v);
    same((long)head.frame.y, -40, "moving on pulls the header back");
    v.set_content_y(780.0f);
    frame(v);
    same((long)head.frame.y, -20, "moving back brings it half way");
    v.set_content_y(700.0f);
    frame(v);
    same((long)head.frame.y, 0, "and all the way");
}

// Drags the view from y0 to y1 over `steps` frames, then lets go.
void drag(dil::ListView& v, float y0, float y1, int steps)
{
    dil::input::press(1, 100.0f, y0, g_now);
    frame(v);
    for (int i = 1; i <= steps; ++i)
    {
        dil::input::move(1, 100.0f, y0 + (y1 - y0) * (float)i / (float)steps, g_now);
        frame(v);
    }
    dil::input::release(1, 100.0f, y1, g_now);
    frame(v);
}

void snapping()
{
    Scope s;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.snap_mode    = dil::ListView::SnapToItem;
    v.delegate     = s.hooks(false);
    frame(v);

    // A slow drag of 50 px: it comes to rest on a row.
    drag(v, 250.0f, 200.0f, 25);
    frames(v, 120);
    const long y = (long)v.content_y();
    check(y % 30 == 0, "snapped to a row: " + std::to_string(y));

    // A flick: further, still on a row.
    drag(v, 280.0f, 80.0f, 4);
    frames(v, 200);
    const long y2 = (long)v.content_y();
    check(y2 > y && y2 % 30 == 0, "a flick comes to rest on a row further on: " + std::to_string(y2));

    // One item at a time.
    v.snap_mode = dil::ListView::SnapOneItem;
    const long y3 = (long)v.content_y();
    drag(v, 280.0f, 80.0f, 4);
    frames(v, 200);
    same((long)v.content_y(), y3 + 30, "SnapOneItem moves one row however hard the flick");

    // StrictlyEnforceRange: the row at the range is current, and a flick rests there.
    v.snap_mode                 = dil::ListView::NoSnap;
    v.highlight_range_mode      = dil::ListView::StrictlyEnforceRange;
    v.preferred_highlight_begin = 60.0f;
    v.preferred_highlight_end   = 90.0f;
    v.set_current_index(10);
    frames(v, 200);
    same((long)v.content_y(), 300 + 60 - 60, "row 10 at the range's beginning: the range is added before row 0");
    same((long)(v.item_at_index(10)->frame.y), 60, "row 10 sits at 60 px");
    drag(v, 250.0f, 150.0f, 20);
    frames(v, 200);
    check(v.item_at_index(v.current_index()) != nullptr &&
              (long)v.item_at_index(v.current_index())->frame.y == 60,
          "after a drag the current row rests at the range: row " + std::to_string(v.current_index()));
    check(v.current_index() > 10, "and it is a later row");
}

} // namespace

int main()''')
t.rep(r'''    positioning();
    horizontal();''', r'''    positioning();
    horizontal();
    current_row();
    extras();
    snapping();''')
t.save()
print('ok')
