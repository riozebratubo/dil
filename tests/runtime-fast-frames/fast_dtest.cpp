// Fast frames (2026-10-20, "Fast frames" in dil/runtime/dil.h): a fast frame
// rewrites last frame's draw list where fast animations moved things; this
// checks it comes out as a full frame would, and that it refuses what it
// cannot draw.
//
//   .\tests\runtime-fast-frames\fast-dtest.ps1
//
// dil::test::Screen draws through begin_region(), which fast frames leave
// alone (a host's own windows draw that way); the frames here are drawn as a
// host draws its screen, through begin_fullscreen().
#include "fast-test.dil.h"

#include "dil/runtime/dil_animation.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

constexpr float kDt = 0.016f;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    o.dt     = kDt;
    return o;
}

double g_now = 100.0;

// A frame as a host draws its screen: what fast frames note their items in.
void full(Screen<ui::FastTest>& s, float dt = kDt)
{
    dil::run_frame_tasks();
    g_now += dt;
    dil::set_frame_time(dt, g_now);
    const dil::Rect r{ 0.0f, 0.0f, 400.0f, 400.0f };
    dil::set_display(r);
    dil::Frame f = dil::begin_fullscreen(1.0f, r);
    (*s).build(f.ctx);
    dil::end(f);
}

// What the frame just drawn asked of the next.
dil::FrameWants wants() { return dil::take_frame_wants(); }

// Full frames until only fast animations ask for the next: a screen's first
// frames have their own reasons (its first layout, a font). False if that
// never happens.
bool settle(Screen<ui::FastTest>& s)
{
    for (int i = 0; i < 30; ++i)
    {
        full(s);
        const dil::FrameWants w = wants();
        if (w.next && w.fast_only)
            return true;
    }
    return false;
}

bool fast(float dt = kDt)
{
    g_now += dt;
    dil::set_frame_time(dt, g_now);
    return dil::fast_frame(dt);
}

std::vector<dil::DrawVert> verts() { return dil::draw_list().vertices(); }

// The same drawing, to what a fast frame's arithmetic leaves: positions to a
// sixteenth of a pixel, colours to two steps a channel.
std::string differs(const std::vector<dil::DrawVert>& a, const std::vector<dil::DrawVert>& b)
{
    char buf[200];
    if (a.size() != b.size())
    {
        snprintf(buf, sizeof buf, "%zu vertices against %zu", a.size(), b.size());
        return buf;
    }
    for (size_t i = 0; i < a.size(); ++i)
    {
        const dil::DrawVert& x = a[i];
        const dil::DrawVert& y = b[i];
        bool col = true;
        for (int sh = 0; sh < 32; sh += 8)
            col = col && abs((int)((x.col >> sh) & 0xFF) - (int)((y.col >> sh) & 0xFF)) <= 2;
        if (fabsf(x.pos.x - y.pos.x) > 1.0f / 16.0f || fabsf(x.pos.y - y.pos.y) > 1.0f / 16.0f ||
            x.uv.x != y.uv.x || x.uv.y != y.uv.y || !col)
        {
            snprintf(buf, sizeof buf, "vertex %zu: fast (%.3f,%.3f %08x) full (%.3f,%.3f %08x)", i,
                     (double)x.pos.x, (double)x.pos.y, x.col, (double)y.pos.x, (double)y.pos.y, y.col);
            return buf;
        }
    }
    return std::string();
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

// Fast frames, then a full frame that moves nothing (dt 0): the two lists
// must be the same drawing.
void same_as_full(Screen<ui::FastTest>& s, int n, const std::string& what)
{
    for (int i = 0; i < n; ++i)
    {
        check(fast(), what + ": fast frame " + std::to_string(i) + " drawn");
        const dil::FrameWants w = wants();
        check(w.next && w.fast_only, what + ": a fast frame asks for another");
    }
    const std::vector<dil::DrawVert> drawn = verts();
    full(s, 0.0f);
    wants();
    const std::string d = differs(drawn, verts());
    check(d.empty(), what + ": the fast frames drew what a full frame draws: " + d);
}

} // namespace

DIL_TEST(Fast, turning_is_drawn_as_a_full_frame_would)
{
    Screen<ui::FastTest> s(opts());
    check(settle(s), "only the turning box asks for frames");
    const dil::FastCounters before = dil::fast_counters();
    same_as_full(s, 1, "one frame");
    full(s);
    wants();
    same_as_full(s, 12, "twelve frames");
    check(dil::fast_counters().drawn - before.drawn == 13, "thirteen fast frames counted");
}

DIL_TEST(Fast, fading_is_drawn_as_a_full_frame_would)
{
    Screen<ui::FastTest> s(opts());
    s->set_spinning(false);
    s->set_fading(true);
    full(s);
    full(s);
    wants();
    same_as_full(s, 10, "fading");
}

DIL_TEST(Fast, a_layer_refuses)
{
    Screen<ui::FastTest> s(opts());
    s->set_layered(true);
    full(s);
    full(s);
    wants();
    check(!fast(), "a box drawn through its own layer is not rewritten");
}

DIL_TEST(Fast, a_hidden_target_draws_nothing_new)
{
    Screen<ui::FastTest> s(opts());
    s->set_hidden(true);
    full(s);
    full(s);
    wants();
    const std::vector<dil::DrawVert> was = verts();
    const dil::FastCounters before = dil::fast_counters();
    check(fast(), "nothing on screen to rewrite: a fast frame all the same");
    check(differs(was, verts()).empty(), "and the list is as it was");
    const dil::FrameWants w = wants();
    check(!w.next && w.at >= dil::kNever, "an unseen spinner asks for no more frames");
    check(dil::fast_counters().unseen - before.unseen == 1, "counted as unseen");
}

DIL_TEST(Fast, a_target_outside_its_clip_is_unseen)
{
    Screen<ui::FastTest> s(opts());
    s->set_spinning(false);
    s->set_farSpin(true);
    check(settle(s), "only the clipped spinner asks for frames");
    const dil::FastCounters before = dil::fast_counters();
    check(fast(), "a fast frame");
    const dil::FrameWants w = wants();
    check(!w.next, "drawn wholly outside its clip: no more frames asked for it");
    check(dil::fast_counters().unseen - before.unseen == 1, "counted as unseen");
}

DIL_TEST(Fast, an_animation_about_to_end_refuses)
{
    Screen<ui::FastTest> s(opts());
    s->set_spinning(false);
    s->set_finite(true);
    full(s);   // starts it
    full(s);   // first step
    wants();
    // 40 ms long: a fast frame of 16 ms is fine while more than 16 ms are left.
    int drawn = 0;
    while (fast() && drawn < 10)
    {
        wants();
        ++drawn;
    }
    check(drawn >= 1 && drawn < 3, "fast frames until the step that would end it (" + std::to_string(drawn) + ")");
    full(s);   // the component ends it, and says so
    full(s);
    const dil::FrameWants w = wants();
    check(!w.next, "ended: nothing asks for frames");
}

DIL_TEST(Fast, another_list_in_between_refuses)
{
    Screen<ui::FastTest> s(opts());
    full(s);
    full(s);
    wants();
    s.frame();   // begin_region: a list of its own, as a host's popup window draws
    wants();
    check(!fast(), "the list drawn last is not the one the blocks were noted in");
    full(s);
    wants();
    check(fast(), "after a full frame, fast frames again");
}

DIL_TEST(Fast, a_fast_frame_knows_its_damage)
{
    Screen<ui::FastTest> s(opts());
    check(settle(s), "only the turning box asks for frames");
    dil::DamageTracker d;
    bool               all = false;
    d.frame(dil::draw_list(), 400, 400, 0, all);   // the first: everything
    check(fast(), "a fast frame");
    wants();
    const dil::ClipRect k = dil::fast_frame_damage();
    // The box is 80 x 40 at (100, 100), turning about its centre (140, 120).
    check(!k.empty() && k.x0 <= 110.0f && k.x1 >= 170.0f && k.y0 <= 105.0f && k.y1 >= 135.0f,
          "its damage covers the turning box");
    check(k.x0 >= 90.0f && k.x1 <= 190.0f && k.y0 >= 70.0f && k.y1 <= 170.0f, "and not much more");
    const dil::ClipRect shown = d.known(k, all);
    check(!all && !shown.empty(), "the tracker takes it: no full frame");
    // A full frame after it: the tiles the fast frame changed count as
    // changed, whatever they hash to now.
    full(s, 0.0f);
    wants();
    const dil::ClipRect next = d.frame(dil::draw_list(), 400, 400, 0, all);
    check(!all && !next.empty() && next.x0 <= 110.0f && next.x1 >= 160.0f, "the next full frame redraws them");
}

// Full frames until nothing asks for one.
void idle_out(Screen<ui::FastTest>& s)
{
    for (int i = 0; i < 40; ++i)
    {
        full(s);
        if (!wants().next)
            return;
    }
}

DIL_TEST(Fast, a_stack_slide_moves_in_fast_frames)
{
    Screen<ui::FastTest> s(opts());
    s->set_spinning(false);
    s->set_stackOn(true);
    idle_out(s);
    s->set_stackPush(true);
    full(s);   // the push: the slide starts in the next frame
    wants();
    full(s);   // its first step, where the moving page is noted
    const dil::FrameWants w = wants();
    check(w.next && w.fast_only, "the slide asks for fast frames");
    for (int i = 0; i < 6; ++i)
    {
        check(fast(), "slide fast frame " + std::to_string(i));
        wants();
    }
    const dil::ClipRect k = dil::fast_frame_damage();
    check(!k.empty() && k.x1 <= 201.0f && k.y1 <= 121.0f, "its damage stays inside the stack's box");
    // A full frame at the same point of the slide: the pages placed by layout.
    const std::vector<dil::DrawVert> drawn = verts();
    full(s, 0.0f);
    wants();
    const std::vector<dil::DrawVert> laid = verts();
    bool same = drawn.size() == laid.size();
    for (size_t i = 0; same && i < drawn.size(); ++i)
        same = fabsf(drawn[i].pos.x - laid[i].pos.x) <= 0.51f && fabsf(drawn[i].pos.y - laid[i].pos.y) <= 0.51f &&
               drawn[i].col == laid[i].col;
    check(same, "the fast frames drew the page where layout puts it, to half a pixel (" +
                    std::to_string(drawn.size()) + " / " + std::to_string(laid.size()) + " vertices)");
    // To the end: the last step is a full frame, which lays the pages out.
    int n = 0;
    while (n < 200)
    {
        if (!fast())
            full(s);
        ++n;
        if (!wants().next)
            break;
    }
    check(n < 200, "the slide ends");
}

DIL_TEST(Fast, a_growing_scale_is_drawn_again_before_it_coarsens)
{
    Screen<ui::FastTest> s(opts());
    s->set_spinning(false);
    s->set_growing(true);
    full(s);
    full(s);
    wants();
    // A circle tessellated as a dot and stretched to its size shows corners:
    // a fast frame that would grow it past 15% leaves it, and the next frame
    // is a full one, which draws it again.
    int fast_n = 0, full_n = 0;
    for (int i = 0; i < 70; ++i)
    {
        if (fast())
            ++fast_n;
        else
        {
            full(s);
            ++full_n;
        }
        if (!wants().next)
            break;
    }
    check(fast_n >= 3, "fast frames while it grows a little (" + std::to_string(fast_n) + ")");
    check(full_n >= 5, "full frames whenever it has grown a lot (" + std::to_string(full_n) + ")");
}

// What the Windows and Linux hosts do for a popup menu that is an OS window
// of its own: its frame, drawn after the screen's, with the screen's list kept
// aside. `draw` is what the popup's frame draws.
template <class F>
void popup_frame(F draw)
{
    static dil::DrawList kept;
    std::swap(kept, dil::draw_list());
    draw();
    std::swap(kept, dil::draw_list());
    wants();
}

DIL_TEST(Fast, a_popup_frame_keeps_the_screens_list)
{
    Screen<ui::FastTest> s(opts());
    check(settle(s), "only the turning box asks for frames");
    popup_frame([] {
        const dil::Rect r{ 0.0f, 0.0f, 120.0f, 80.0f };
        dil::Frame      f = dil::begin_region(r, 1.0f);
        dil::end(f);
    });
    check(fast(), "a popup with nothing moving in it: fast frames go on");
}

DIL_TEST(Fast, a_target_drawn_in_a_popup_refuses)
{
    Screen<ui::FastTest> s(opts());
    check(settle(s), "only the turning box asks for frames");
    popup_frame([&s] { s.frame(); });   // the box drawn in the popup's frame too
    check(!fast(), "drawn in another window's list: full frames move it there");
}

DIL_TEST(Fast, switched_off)
{
    Screen<ui::FastTest> s(opts());
    dil::set_fast_frames(false);
    full(s);
    full(s);
    wants();
    check(!fast(), "DIL_NO_FAST: every frame a full one");
    dil::set_fast_frames(true);
    full(s);
    wants();
    check(fast(), "and back on");
}

namespace {

// The rest of the screen built where the frame time already is: a full frame
// the host draws in place of a fast one that refused.
void full_here(Screen<ui::FastTest>& s)
{
    const dil::Rect r{ 0.0f, 0.0f, 400.0f, 400.0f };
    dil::set_display(r);
    dil::Frame f = dil::begin_fullscreen(1.0f, r);
    (*s).build(f.ctx);
    dil::end(f);
}

// `ms` of frames, drawn as a host draws them while the box turns: fast frames
// while only fast animations ask, and a full one when the deadline a full
// frame asked for comes due, when something wants a full frame, or when a
// fast frame refuses (dil_app_win32.cpp's draw_frame). Counts the fast ones.
int host_for(Screen<ui::FastTest>& s, int ms)
{
    full(s);
    dil::FrameWants w   = wants();
    double          at  = w.at;
    bool            fst = w.next && w.fast_only;
    int             n   = 0;
    const double    end = g_now + ms / 1000.0;
    while (g_now < end)
    {
        g_now += kDt;
        dil::set_frame_time(kDt, g_now);
        if (fst && g_now < at && dil::fast_frame(kDt))
        {
            ++n;
            w = wants();
            fst = w.next && w.fast_only;
            if (w.at < at)
                at = w.at;
            continue;
        }
        full_here(s);
        w   = wants();
        at  = w.at;
        fst = w.next && w.fast_only;
    }
    return n;
}

} // namespace

// 2026-10-24: a Timer counts on the frame clock. Fast frames tick nothing, and
// the full frame after a run of them has a dt of one frame, so a Timer that
// added up dt ran seconds late while a spinner turned (an app's ToolTip
// delay, button holds, toasts).
DIL_TEST(Fast, a_timer_keeps_time_through_fast_frames)
{
    Screen<ui::FastTest> s(opts());
    check(settle(s), "only the turning box asks for frames");
    s->set_timing(true);
    const int fasts = host_for(s, 440);
    check(fasts > 10, "fast frames drawn while it waits (" + std::to_string(fasts) + ")");
    check(s->fired() == 0, "not before its 500 ms");
    host_for(s, 120);
    check(s->fired() == 1, "fired by 560 ms, fast frames and all (" + std::to_string(s->fired()) + ")");
}

// The same for an animation's delay, which sleeps until it runs out.
DIL_TEST(Fast, an_animation_delay_keeps_time_through_fast_frames)
{
    Screen<ui::FastTest> s(opts());
    check(settle(s), "only the turning box asks for frames");
    const float x0 = s.find("#late").rect().x;
    s->set_lateX(100.0);
    const int fasts = host_for(s, 440);
    check(fasts > 10, "fast frames drawn while it waits (" + std::to_string(fasts) + ")");
    check(s.find("#late").rect().x == x0, "still during its 500 ms delay");
    host_for(s, 260);
    const float moved = s.find("#late").rect().x - x0;
    check(fabsf(moved - 100.0f) < 0.5f,
          "moved all the way by 700 ms (delay 500 + 100), fast frames and all (" + std::to_string(moved) + ")");
}

// A Timer restarted from its own handler counts from the frame it fired in,
// not from the next one: 100 ms at 16 ms frames is 7 frames a round, and a
// round a frame late (8) would fire only 8 times in 1120 ms instead of 10.
DIL_TEST(Fast, a_timer_restarted_from_its_handler_keeps_its_period)
{
    Screen<ui::FastTest> s(opts());
    s->set_spinning(false);
    s->set_chain(true);
    full(s);   // turns it on: the count starts here
    for (int i = 0; i < 70; ++i)
        full(s);
    check(s->chained() == 10, "ten rounds of 7 frames in 70 (" + std::to_string(s->chained()) + ")");
}

namespace {
int g_fired = 0;
void count_fired(void*) { ++g_fired; }

dil::Ctx at_time(double t, float dt)
{
    dil::set_frame_time(dt, t);
    dil::Ctx c;
    c.time = t;
    c.dt   = dt;
    return c;
}
} // namespace

// A start() between frames after an idle spell -- C++ calling into a screen
// with no frame running -- has only the last frame's time to go by, long
// past: counted from it, the Timer fired at the next frame. It counts from
// that next frame instead; a start() inside a frame counts from that frame.
DIL_TEST(Fast, a_timer_started_between_frames_does_not_count_the_idle_time)
{
    dil::Timer t;
    t.interval    = 500.0f;
    t.on_trigger  = &count_fired;
    g_fired       = 0;
    t.tick(at_time(200.0, kDt));   // a frame, then ten seconds of nothing
    t.start();                     // between frames: frame_time() is 200.0
    t.tick(at_time(210.0, 10.0f));
    check(g_fired == 0, "not fired by the frame that ends the idle spell");
    t.tick(at_time(210.3, kDt));
    check(g_fired == 0, "nor 300 ms after it");
    t.tick(at_time(210.5, kDt));
    check(g_fired == 1, "fired 500 ms after it");

    // Started inside a frame (a handler after the tick): from that frame.
    t.start();
    t.tick(at_time(210.516, kDt));
    t.tick(at_time(211.0, kDt));
    check(g_fired == 2, "500 ms from the frame it was started in, not the next");
}


namespace {
dil::Timer* g_restarts = nullptr;
void restart_it(void*)
{
    ++g_fired;
    if (g_fired < 1000 && g_restarts)
        g_restarts->restart();
}
} // namespace

// Review 2026-11-13c: a repeating Timer keeps its beat. Each interval was
// timed from the frame that found it due -- always a little late, a frame
// comes when it comes -- so 40 ms at 60 Hz came every third frame, 50 ms, and
// a one-second clock lost a frame's wait with every tick. The next one is due
// an interval after this one WAS due; only a frame late by a whole interval
// or more starts the count over (what piled up is still dropped).
DIL_TEST(Fast, a_repeating_timer_keeps_its_beat_between_frames)
{
    dil::Timer t;
    t.interval   = 40.0f;
    t.repeat     = true;
    t.on_trigger = &count_fired;
    g_fired      = 0;
    const double f = 1.0 / 60.0;
    t.tick(at_time(300.0, (float)f));
    t.start();
    for (int i = 1; i <= 600; ++i)   // ten seconds of frames
        t.tick(at_time(300.0 + i * f, (float)f));
    check(g_fired >= 248 && g_fired <= 250, "40 ms for ten seconds at 60 Hz: 250 times (" + std::to_string(g_fired) + ")");   // 200

    // A frame late by more than an interval: one tick for it, and from there.
    t.stop();
    g_fired    = 0;
    t.interval = 100.0f;
    t.tick(at_time(400.0, (float)f));
    t.start();
    t.tick(at_time(400.0 + f, (float)f));
    t.tick(at_time(401.0, 1.0f));   // a stall of nearly ten intervals
    check(g_fired == 1, "a stalled frame: one tick, not ten (" + std::to_string(g_fired) + ")");
    t.tick(at_time(401.05, (float)f));
    check(g_fired == 1, "...and the next a whole interval after it");
    t.tick(at_time(401.1, (float)f));
    check(g_fired == 2, "...which then comes");
    t.stop();
}

// `triggeredOnStart: true` with an onTriggered that says restart(): start()
// called the handler, which called start(), until the stack ran out.
DIL_TEST(Fast, a_timer_restarted_by_its_first_tick_does_not_recurse)
{
    dil::Timer t;
    t.interval           = 100.0f;
    t.triggered_on_start = true;
    t.on_trigger         = &restart_it;
    g_restarts           = &t;
    g_fired              = 0;
    t.tick(at_time(500.0, kDt));
    t.start();
    check(g_fired == 1, "one first tick (" + std::to_string(g_fired) + ")");
    check(t.running, "and it runs");
    g_restarts = nullptr;
    t.stop();
}
