// The DIL framework review of 2026-11-02f (core runtime): each check failed
// before its fix. Built and run by tests\regress\dtest-run.ps1, in
// tests\regress\probes-material-bundle.ps1's exe.
//
//   .\tests\regress\framework-1102f\framework-1102f-dtest.ps1
#include "framework-1102f.dil.h"

#include "dil/runtime/dil_handlers.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdint.h>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts(float w, float h, float scale = 1.0f)
{
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = scale;
    return o;
}

} // namespace

// Handlers that create into a list or a container while it is being walked
// (review 2026-11-02f): a created card's animation finishing and making its
// owner create more (Created::sync_all), a Timer creating beside itself (a
// container's tick). Both crashed.



DIL_TEST(Created, a_finish_that_creates_into_the_stepped_list)
{
    dil::test::ScreenOptions o;
    o.width = 300.0f; o.height = 300.0f; o.scale = 1.0f;
    Screen<ui::CreatedReenter> s(o);
    for (int i = 0; i < 40; ++i)
        s.frame();
    EXPECT_COMPARE((int)s->made(), 201);
}

// A Timer among a container's children whose handler creates into that
// container, while the container's tick is walking its children.
DIL_TEST(Created, a_timer_that_creates_beside_itself)
{
    dil::test::ScreenOptions o;
    o.width = 300.0f; o.height = 300.0f; o.scale = 1.0f;
    Screen<ui::TimerCreates> s(o);
    for (int i = 0; i < 60; ++i)
        s.frame();
    EXPECT_COMPARE((int)s->fired(), 20);
}

// MouseArea with a drag target, as the reference orders a release (review 2026-11-02f):
// a drag that ends is not a click, onReleased sees drag.active, and a slow drag
// past the hold time is no press-and-hold.
//
//   .\tests\regress\framework-1102f\framework-1102f-dtest.ps1



DIL_TEST(MouseDrag, a_drag_is_not_a_click)
{
    Screen<ui::MouseDrag> s(opts(400.0f, 400.0f));
    EXPECT2(s.settle(), "settles");
    s.press(1, 50, 50);
    for (int i = 1; i <= 10; ++i)
        s.move(1, 50 + i * 8.0f, 50);
    s.release(1, 130, 50);
    s.frames(2);
    EXPECT_COMPARE((int)s->releases(), 1);
    EXPECT_COMPARE((int)s->clicks(), 0);
    EXPECT2(s->activeAtRelease(), "onReleased still reads drag.active");
}

DIL_TEST(MouseDrag, a_slow_drag_is_no_press_and_hold)
{
    Screen<ui::MouseDrag> s(opts(400.0f, 400.0f));
    EXPECT2(s.settle(), "settles");
    s.press(1, 50, 50);
    s.move(1, 70, 50);   // past the threshold: dragging
    s.frames(90);        // 1.5 s held, still dragging
    s.move(1, 72, 50);
    s.release(1, 72, 50);
    s.frames(2);
    EXPECT_COMPARE((int)s->holds(), 0);
    EXPECT_COMPARE((int)s->clicks(), 0);
}

DIL_TEST(MouseDrag, a_tap_still_clicks_and_a_hold_still_holds)
{
    Screen<ui::MouseDrag> s(opts(400.0f, 400.0f));
    EXPECT2(s.settle(), "settles");
    s.press(1, 50, 50);
    s.release(1, 50, 50);
    s.frames(2);
    EXPECT_COMPARE((int)s->clicks(), 1);
    EXPECT2(!s->activeAtRelease(), "no drag on a tap");
    s.frames(30);        // past the double-click interval
    s.press(1, 50, 50);
    s.frames(90);
    s.release(1, 50, 50);
    s.frames(2);
    EXPECT_COMPARE((int)s->holds(), 1);
    EXPECT_COMPARE((int)s->clicks(), 1);
}

// The item being dragged destroyed mid-drag: the drag ends, and the DropArea
// it was over hears it leave (review 2026-11-02f; the drag
// destructor cancels the drag).



DIL_TEST(DragGone, the_drag_ends_with_its_item)
{
    dil::test::ScreenOptions o;
    o.width = 300.0f; o.height = 300.0f; o.scale = 1.0f;
    Screen<ui::DragGone> s(o);
    s.frames(4);
    EXPECT2(s->over(), "the drag is over the area");
    EXPECT2(dil::drag_active(), "a drag is on");
    s->set_shown(false);
    s.frames(4);
    EXPECT2(!dil::drag_active(), "no drag once its item is gone");
    EXPECT2(!s->over(), "the area no longer contains a drag");
    EXPECT_COMPARE((int)s->exits(), 1);
}

// A created item put into a container inside itself is refused
// setParentItem refuses it: two boxes in each other's slot hung the first hover
// (review 2026-11-02f).



DIL_TEST(Reparent, a_cycle_is_refused)
{
    dil::test::ScreenOptions o;
    o.width = 300.0f; o.height = 300.0f; o.scale = 1.0f;
    Screen<ui::ReparentCycle> s(o);
    s.frames(2);
    s->fn_go(dil::Ctx{});
    s.frames(3);
    s.tap(25, 25);
    s.hover(30, 30);
    s.frames(2);
    EXPECT_COMPARE((int)s->done(), 1);
    EXPECT_COMPARE((int)s->onBoard(), 1);   // a stayed; b went into a's slot
}

// Anchors to hidden siblings, against (the reference run: label at scene 94,65),
// and a hidden Loader's onLoaded (review 2026-11-02f).



DIL_TEST(HiddenAnchor, beside_a_hidden_sibling)
{
    Screen<ui::HiddenAnchor> s(opts(400.0f, 300.0f));
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#label").rect();
    EXPECT_COMPARE(r.x, 94.0f);   // expected: 50 + 10 + 30 + 4
    EXPECT_COMPARE(r.y, 65.0f);   // expected: 40 + 5 + 20
    // The badge is anchored to the box's corner, hidden: the note beside it.
    const dil::Rect n = s.find("#note").rect();
    EXPECT_COMPARE(n.x, 290.0f);  // 50 + 300 - 20 - 40
    EXPECT_COMPARE(n.y, 225.0f);  // 40 + 200 - 20 + 10 - 5
}

DIL_TEST(HiddenAnchor, the_same_once_shown)
{
    Screen<ui::HiddenAnchor> s(opts(400.0f, 300.0f));
    EXPECT2(s.settle(), "settles");
    s->set_iconShown(true);
    EXPECT2(s.settle(), "settles again");
    EXPECT_COMPARE(s.find("#icon").rect().x, 60.0f);
    EXPECT_COMPARE(s.find("#label").rect().x, 94.0f);
    s->set_iconShown(false);
    EXPECT2(s.settle(), "and hidden again");
    EXPECT_COMPARE(s.find("#label").rect().x, 94.0f);
}

DIL_TEST(HiddenAnchor, a_hidden_loader_says_loaded)
{
    dil::test::ScreenOptions o;
    o.width = 100.0f; o.height = 100.0f; o.scale = 1.0f;
    Screen<ui::HiddenLoader> s(o);
    s.frames(2);
    s->set_on(true);
    s.frames(3);
    EXPECT_COMPARE((int)s->loads(), 1);
}

// Negative z under the parent, as it draws it (review 2026-11-02f), and
// siblings written out of z order.



DIL_TEST(NegZ, below_its_parent)
{
    dil::test::ScreenOptions o;
    o.width = 200.0f; o.height = 200.0f; o.scale = 1.0f;
    Screen<ui::NegZ> s(o);
    EXPECT2(s.settle(), "settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "grabs");
    auto px = [&](int x, int y) { return &bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4]; };
    const uint8_t* over = px(100, 100);
    EXPECT2(over[0] > 200 && over[2] < 60, "the parent's red covers its z:-1 child, as usual");
    const uint8_t* blue = px(140, 140);
    EXPECT2(blue[2] > 200 && blue[0] < 60, "the child shows where the parent is not");
    const uint8_t* top = px(125, 175);
    EXPECT2(top[1] > 200 && top[0] < 60 && top[2] < 60, "the highest z of three siblings is on top");
}

// Centred anchors land on whole units, as the alignWhenCentered (default true)
// puts them (review 2026-11-02f).



DIL_TEST(CenterRound, centred_lands_on_whole_units)
{
    dil::test::ScreenOptions o;
    o.width = 300.0f; o.height = 300.0f; o.scale = 1.0f;
    Screen<ui::CenterRound> s(o);
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#dot").rect();
    EXPECT_COMPARE(r.x, 26.0f);   // expected: round(101/2) - round(50/2) = 51 - 25
    EXPECT_COMPARE(r.y, 16.0f);   // expected: round(51/2) - round(20/2) = 26 - 10
    const dil::Rect h = s.find("#hc").rect();
    EXPECT_COMPARE(h.x, 35.0f);   // 51 - round(15.5) = 51 - 16
    EXPECT_COMPARE(h.y, 21.0f);   // 26 - round(4.5) = 26 - 5
    const dil::Rect e = s.find("#exact").rect();
    EXPECT_COMPARE(e.x, 25.5f);   // alignWhenCentered: false: 51 - 51/2 (its own half unrounded)
    EXPECT_COMPARE(e.y, 15.5f);
}

// At a scale that is not whole, the rounding is in dp, as the is in its
// device-independent units.
DIL_TEST(CenterRound, rounded_in_dp)
{
    dil::test::ScreenOptions o;
    o.width = 300.0f; o.height = 300.0f; o.scale = 2.0f;
    Screen<ui::CenterRound> s(o);
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#dot").rect();
    EXPECT_COMPARE(r.x, 52.0f);   // 26 dp
    EXPECT_COMPARE(r.y, 32.0f);
}

// Timer as usual (review 2026-11-02f): a new interval while it runs
// starts the count over; start() on a running Timer does nothing; restart()
// starts over, triggeredOnStart included.



DIL_TEST(TimerInterval, a_new_interval_counts_from_the_change)
{
    dil::test::ScreenOptions o;
    o.width = 100.0f; o.height = 100.0f; o.scale = 1.0f;
    Screen<ui::TimerInterval> s(o);
    s.frames(36);                 // ~0.6 s at 60 Hz
    EXPECT_COMPARE((int)s->fired(), 0);
    s->set_ms(500);
    s.frames(12);                 // ~0.8 s: the reference is 0.2 s into its new 0.5 s
    EXPECT_COMPARE((int)s->fired(), 0);
    s.frames(24);                 // ~1.2 s: past 0.6 + 0.5
    EXPECT_COMPARE((int)s->fired(), 1);
}

DIL_TEST(TimerInterval, start_on_a_running_timer_changes_nothing)
{
    dil::test::ScreenOptions o;
    o.width = 100.0f; o.height = 100.0f; o.scale = 1.0f;
    Screen<ui::TimerStart> s(o);
    s.frames(2);
    // A start every 0.2 s for 1.2 s: the reference fires at the first start (triggeredOnStart)
    // and 0.5 s later, and then again only once it is started after that.
    for (int i = 0; i < 6; ++i)
    {
        s->fn_poke(dil::Ctx{});
        s.frames(12);
    }
    EXPECT_COMPARE((int)s->fired(), 4);   // 0.0 on start + 0.5 timeout, 0.6 on start + 1.1 timeout
}

DIL_TEST(TimerInterval, restart_starts_over)
{
    dil::test::ScreenOptions o;
    o.width = 100.0f; o.height = 100.0f; o.scale = 1.0f;
    Screen<ui::TimerStart> s(o);
    s.frames(2);
    // A restart every 0.2 s: each fires triggeredOnStart, and the 0.5 s count
    // never runs out until they stop.
    for (int i = 0; i < 6; ++i)
    {
        s->fn_again(dil::Ctx{});
        s.frames(12);
    }
    EXPECT_COMPARE((int)s->fired(), 6);
    s.frames(24);   // 0.4 s more: 0.6 s after the last restart
    EXPECT_COMPARE((int)s->fired(), 7);
}
