// Controls review 26 (2026-11-21, fourth pass): the fixes, one suite each.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1121d -Dil controls-1121d-probe.dil -Cpp controls_1121d_dtest.cpp
#include "controls-1121d-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_pick.h"

#include <math.h>
#include <stdio.h>

#include <string>
#include <vector>

using dil::test::Screen;
using P = ui::Controls1121dProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    return o;
}

// Two fingers about (200, 200), `from` and then `to` dp either side of it.
void spread(Screen<P>& s, float from, float to, bool press_first, int steps = 12)
{
    if (press_first)
    {
        s.press(1, 200.0f - from, 200.0f);
        s.press(2, 200.0f + from, 200.0f);
    }
    for (int i = 1; i <= steps; ++i)
    {
        const float d = from + (to - from) * (float)i / (float)steps;
        s.move(1, 200.0f - d, 200.0f);
        s.move(2, 200.0f + d, 200.0f);
    }
}

void lift(Screen<P>& s, float at)
{
    s.release(1, 200.0f - at, 200.0f);
    s.release(2, 200.0f + at, 200.0f);
    s.frames(2);
}

// ---- fake pickers: remember the answer to give -----------------------------

dil::platform::PickDone g_done;
dil::platform::OpenRequest g_open;
dil::platform::SaveRequest g_save;

bool fake_open(const dil::platform::OpenRequest& q, dil::platform::PickDone done)
{
    g_open = q;
    g_done = done;
    return true;
}

bool fake_save(const dil::platform::SaveRequest& q, dil::platform::PickDone done)
{
    g_save = q;
    g_done = done;
    return true;
}

} // namespace

// ---- 1. PinchHandler limits on a scaled target ------------------------------

// Spread from 40 to 160 dp apart (4x) on a target already at 2: it stops at
// maximumScale 4 -- it went to 8 and was cut -- and closing to 120 apart
// (three quarters) takes it to 3 at once, with no dead zone.
DIL_TEST(R26Pinch, a_scaled_target_stops_at_the_limit_and_comes_straight_back)
{
    Screen<P> s(opts());
    s.frames(2);
    COMPARE_NEAR(s->zoom(), 2.0, 0.001);
    spread(s, 20.0f, 80.0f, true);
    VERIFY(s->pinching());
    COMPARE_NEAR(s->zoom(), 4.0, 0.05);
    spread(s, 80.0f, 60.0f, false);
    COMPARE_NEAR(s->zoom(), 3.0, 0.1);
    lift(s, 60.0f);
    VERIFY(!s->pinching());
}

// After a pinch to the limit the app puts the scale back to 1; the next pinch
// zooms from there (it was held at "4 / 4" = 1, never past the reset scale).
DIL_TEST(R26Pinch, a_reset_scale_zooms_again)
{
    Screen<P> s(opts());
    s.frames(2);
    spread(s, 20.0f, 80.0f, true);
    lift(s, 80.0f);
    COMPARE_NEAR(s->zoom(), 4.0, 0.05);
    s.call(&P::fn_resetZoom);
    s.frames(2);
    COMPARE_NEAR(s->zoom(), 1.0, 0.001);
    spread(s, 20.0f, 40.0f, true);
    COMPARE_NEAR(s->zoom(), 2.0, 0.1);
    lift(s, 40.0f);
}

// Closing past minimumScale stops there, and opening again grows at once.
DIL_TEST(R26Pinch, the_lower_limit_is_held_the_same_way)
{
    Screen<P> s(opts());
    s.frames(2);
    spread(s, 80.0f, 10.0f, true, 20);   // an eighth: 2 / 8 -> held at 0.5
    COMPARE_NEAR(s->zoom(), 0.5, 0.02);
    spread(s, 10.0f, 20.0f, false);       // doubled from there
    COMPARE_NEAR(s->zoom(), 1.0, 0.05);
    lift(s, 20.0f);
}

// ---- 2-5. FileDialog's answers ------------------------------------------------

DIL_TEST(R26FileDialog, no_dialog_says_so_in_error_string)
{
    dil::platform::set_pick_hooks(nullptr, nullptr, nullptr);
    Screen<P> s(opts());
    s.frames(2);
    s.call(&P::fn_openOne);
    s.frames(2);
    COMPARE(s->fdRejected(), 1);
    COMPARE(s->fdError(), std::string("this platform has no file dialog"));
}

DIL_TEST(R26FileDialog, open_files_hands_back_every_file)
{
    dil::platform::set_pick_hooks(&fake_open, &fake_save, nullptr);
    Screen<P> s(opts());
    s.frames(2);
    s.call(&P::fn_openMany);
    VERIFY(g_open.multiple);
    dil::platform::PickResult r;
    r.ok    = true;
    r.paths = { "C:\\a.adbk", "C:\\b.adbk", "C:\\c.adbk" };
    g_done(r);
    s.frames(3);
    COMPARE(s->fdAccepted(), 1);
    COMPARE(s->fdFile(), std::string("C:\\a.adbk"));
    COMPARE(s->fdCount(), 3);
    COMPARE(s->fdLast(), std::string("C:\\c.adbk"));
    COMPARE(s->fdError(), std::string());
    // The app writes selectedFile: the list follows it.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pickName(c, "D:\\other.adbk"); });
    s.frames(2);
    COMPARE(s->fdCount(), 1);
    COMPARE(s->fdLast(), std::string("D:\\other.adbk"));
    // OpenFile asks for one again.
    s.call(&P::fn_openOne);
    VERIFY(!g_open.multiple);
    dil::platform::set_pick_hooks(nullptr, nullptr, nullptr);
}

DIL_TEST(R26FileDialog, a_save_without_source_asks_with_the_suffix_and_reports_errors)
{
    dil::platform::set_pick_hooks(&fake_open, &fake_save, nullptr);
    Screen<P> s(opts());
    s.frames(2);
    s.call(&P::fn_saveNoSource);
    COMPARE(g_save.default_suffix, std::string("adbk"));
    COMPARE(g_save.suggested_name, std::string("deck-2026.adbk"));
    VERIFY(g_save.source_path.empty());
    dil::platform::PickResult fail;
    fail.error = "cannot write X";
    g_done(fail);
    s.frames(3);
    COMPARE(s->fdRejected(), 1);
    COMPARE(s->fdError(), std::string("cannot write X"));
    // A good answer clears it.
    s.call(&P::fn_saveNoSource);
    dil::platform::PickResult ok;
    ok.ok   = true;
    ok.path = "C:\\deck-2026.adbk";
    g_done(ok);
    s.frames(3);
    COMPARE(s->fdAccepted(), 1);
    COMPARE(s->fdFile(), std::string("C:\\deck-2026.adbk"));
    COMPARE(s->fdError(), std::string());
    dil::platform::set_pick_hooks(nullptr, nullptr, nullptr);
}

// ---- 6. the hover veil on a field square at its foot -------------------------

namespace {

const uint8_t* px_at(const dil::test::Bitmap& b, int x, int y)
{
    return &b.rgba[((size_t)y * (size_t)b.w + (size_t)x) * 4];
}

int diff(const uint8_t* a, const uint8_t* b)
{
    int d = 0;
    for (int i = 0; i < 3; ++i)
        d += abs((int)a[i] - (int)b[i]);
    return d;
}

} // namespace

// A style whose filled field is square at the foot (Material, Material You):
// hovering tints its bottom corners as much as the rest of the box. The veil
// was rounded all round, so the corners stayed as they were. A style with a
// round-cornered box has nothing in that corner pixel, and is not checked.
DIL_TEST(R26Field, the_hover_veil_reaches_the_square_bottom_corners)
{
    Screen<P> s(opts());
    s.frames(2);
    const dil::Rect r = s.find("#hoverField").rect();
    s.hover(10.0f, 500.0f);
    s.frames(10);
    const dil::test::Bitmap rest = s.grab().crop(r);
    s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.frames(30);
    const dil::test::Bitmap hot = s.grab().crop(r);
    VERIFY(rest.ok() && hot.ok() && rest.w == hot.w && rest.h == hot.h);
    // Just above the line (1 dp), in the corner, outside a 4 dp curve.
    const int cx = 0, cy = rest.h - 2;
    const int ix = rest.w / 2, iy = rest.h - 2;
    // A round-cornered box (or one with a rim) has nothing of its fill in
    // that pixel at rest: not this case.
    if (px_at(rest, cx, cy)[3] < 128 || diff(px_at(rest, cx, cy), px_at(rest, ix, iy)) > 6)
        return;
    const int inside = diff(px_at(rest, ix, iy), px_at(hot, ix, iy));
    const int corner = diff(px_at(rest, cx, cy), px_at(hot, cx, cy));
    VERIFY2(inside > 6, "hovering tints the field");
    COMPARE_LE(abs(inside - corner), 4);
}

// ---- 7. Drawer focus ----------------------------------------------------------

DIL_TEST(R26Drawer, shut_with_an_editor_focused_it_gives_the_keys_back)
{
    Screen<P> s(opts());
    s.frames(2);
    VERIFY(s->pageFocus());
    s.call(&P::fn_openDrawer);
    s.advance(500);   // a focused field's caret blinks for good: settle() never ends
    VERIFY(s->drawerOpen());
    s.call(&P::fn_focusDrawerField);
    s.frames(2);
    VERIFY(s->drawerFocus());
    s.type("d");
    s.frames(2);
    COMPARE(s->drawerText(), std::string("d"));

    s.call(&P::fn_closeDrawer);
    s.advance(500);   // a focused field's caret blinks for good: settle() never ends
    COMPARE_NEAR(s->drawerPos(), 0.0, 0.001);
    VERIFY(!s->drawerFocus());
    s.type("p");
    s.frames(2);
    COMPARE(s->drawerText(), std::string("d"));
    COMPARE(s->pageText(), std::string("p"));
    VERIFY(s->pageFocus());
}
