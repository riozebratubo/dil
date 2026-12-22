// scroll-runtime-test.cpp ported onto dil/test. Same
// fling-curve, velocity-tracker, coast, limit and gesture-arbitration checks
// against the Android scroll physics, now DIL_TESTs with dil/test's own
// runner instead of a hand-rolled tally. scroll-runtime-test.cpp stays as it
// is (it has no .ps1 of its own -- tests\net-req\runtime-test.ps1 -Name
// scroll-runtime-test runs it).
//
// No .dil, no dilc: dil::ScrollView, dil::Rectangle and dil::Flickable driven
// directly, with a World/Scroller pair local to each DIL_TEST (no file-scope
// state to carry between them).
//
//   .\tests\net-req\scroll-runtime-dtest.ps1

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_fling.h"

#include "dil/test/dil_test.h"

#include <math.h>

#include <string>

namespace {

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

// Within `tol` as a share of what was wanted.
void near_rel(float got, float want, float tol, const std::string& what)
{
    const float slack = fabsf(want) * tol;
    char        b[96];
    snprintf(b, sizeof b, " (got %.3f, want %.3f +/- %.3f)", (double)got, (double)want,
              (double)slack);
    check(fabsf(got - want) <= slack, what + b);
}

void near_abs(float got, float want, float tol, const std::string& what)
{
    char b[96];
    snprintf(b, sizeof b, " (got %.3f, want %.3f +/- %.3f)", (double)got, (double)want,
              (double)tol);
    check(fabsf(got - want) <= tol, what + b);
}

void fixed(dil::Item& it, float w, float h)
{
    it.w_mode = dil::SizeMode::Affine;
    it.w_frac = 0.0f;
    it.w_off  = w;
    it.h_mode = dil::SizeMode::Affine;
    it.h_frac = 0.0f;
    it.h_off  = h;
}

void lay_out(dil::Item& root, const dil::Ctx& c, dil::Rect r)
{
    // A tree built by hand here writes fields straight, with no generated code
    // to mark what it changed (dil::relayout()): lay all of it out, as a
    // screen's layout did before it measured only what changed.
    dil::relayout_all();
    dil::Constraints con;
    con.max_w = r.w;
    con.max_h = r.h;
    root.measure(c, con);
    root.resolve_mirror(false, false);
    root.arrange(c, r);
}

// The host and the frame loop, as a component's build() sees them.
struct World
{
    dil::Ctx c;

    explicit World(float scale = 1.0f)
    {
        c.scale = scale;
        c.px    = 1.0f;
        c.dt    = 1.0f / 60.0f;
        dil::input::reset();
    }

    void frame(dil::Item& root)
    {
        c.time += c.dt;
        dil::input::begin_frame(c);
        dil::route_input(c, root);
        root.tick(c);
        dil::input::end_frame();
    }

    void idle(dil::Item& root, int frames)
    {
        for (int i = 0; i < frames; ++i)
            frame(root);
    }

    void press(dil::Item& root, float x, float y)
    {
        dil::input::press(1, x, y, c.time);
        frame(root);
    }

    void move(dil::Item& root, float x, float y)
    {
        dil::input::move(1, x, y, c.time);
        frame(root);
    }

    void release(dil::Item& root, float x, float y)
    {
        dil::input::release(1, x, y, c.time);
        frame(root);
    }
};

// A ScrollView of `vw` x `vh` over a child `ch` tall, laid out at the origin.
struct Scroller
{
    dil::ScrollView view;
    dil::Rectangle  inner;

    Scroller(World& w, float vw, float vh, float cw, float ch)
    {
        fixed(view, vw, vh);
        fixed(inner, cw, ch);
        view.add(&inner);
        lay_out(view, w.c, dil::Rect{ 0.0f, 0.0f, vw, vh });
    }

    float offset() const { return view.offset(); }
};

// Runs frames until the content has stopped, or `cap` frames have gone by;
// how many frames it took.
int settle(World& w, dil::Item& root, const dil::Flickable& f, int cap = 600)
{
    int n = 0;
    while (n < cap && f.moving())
    {
        w.frame(root);
        ++n;
    }
    return n;
}

} // namespace

//-----------------------------------------------------------------------------
// The curve itself
//-----------------------------------------------------------------------------
//
// The numbers on the right are what android.widget.OverScroller's formulas
// come to for the same velocity and density, worked out separately.

DIL_TEST(Scroll, curve)
{
    near_rel(dil::fling::duration(500.0f, 1.0f),  0.33327f, 0.002f, "duration 500 @1");
    near_rel(dil::fling::duration(2000.0f, 1.0f), 0.92486f, 0.002f, "duration 2000 @1");
    near_rel(dil::fling::duration(5000.0f, 3.0f), 0.80868f, 0.002f, "duration 5000 @3");
    near_rel(dil::fling::duration(8000.0f, 3.0f), 1.14304f, 0.002f, "duration 8000 @3");

    near_rel(dil::fling::distance(500.0f, 1.0f),    58.32f, 0.002f, "distance 500 @1");
    near_rel(dil::fling::distance(2000.0f, 1.0f),  647.40f, 0.002f, "distance 2000 @1");
    near_rel(dil::fling::distance(5000.0f, 3.0f), 1415.19f, 0.002f, "distance 5000 @3");
    near_rel(dil::fling::distance(8000.0f, 3.0f), 3200.52f, 0.002f, "distance 8000 @3");

    // The spline: nothing at the start, everything at the end, and the
    // platform's own values in between -- most of the way covered early.
    float d = 0.0f, v = 0.0f;
    dil::fling::sample(0.0f, d, v);
    near_abs(d, 0.0f, 0.0001f, "spline at 0");
    dil::fling::sample(1.0f, d, v);
    near_abs(d, 1.0f, 0.0001f, "spline at 1");
    near_abs(v, 0.0f, 0.0001f, "spline speed at 1");

    dil::fling::sample(0.10f, d, v);
    near_abs(d, 0.27400f, 0.0005f, "spline at 0.10");
    dil::fling::sample(0.50f, d, v);
    near_abs(d, 0.85841f, 0.0005f, "spline at 0.50");
    dil::fling::sample(0.90f, d, v);
    near_abs(d, 0.99581f, 0.0005f, "spline at 0.90");

    // It only ever climbs, and it never leaves 0..1.
    float last = -1.0f;
    bool  ok   = true;
    for (int i = 0; i <= 200; ++i)
    {
        dil::fling::sample((float)i / 200.0f, d, v);
        ok = ok && d >= last - 1e-6f && d >= 0.0f && d <= 1.0f;
        last = d;
    }
    check(ok, "the spline climbs and stays inside 0..1");
}

//-----------------------------------------------------------------------------
// The velocity the tracker hands it
//-----------------------------------------------------------------------------

DIL_TEST(Scroll, velocity)
{
    // A finger at a steady 600 px a second: the fit says 600.
    {
        World    w;
        Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);
        w.press(s.view, 100.0f, 250.0f);
        for (int i = 1; i <= 12; ++i)
            w.move(s.view, 100.0f, 250.0f - 10.0f * (float)i);
        const dil::EventPoint* p = dil::point_by_id(1);
        check(p != nullptr, "the point is still tracked mid-drag");
        if (p)
            near_rel(p->velocity.y, -600.0f, 0.02f, "steady drag reads 600 px/s");
        w.release(s.view, 100.0f, 120.0f);
    }

    // A finger speeding up into the lift: the fit follows the end of the
    // gesture, not the average over the window. Each frame moves 2 px more
    // than the last, so after n frames the speed is (2n + 1) / dt.
    {
        World    w;
        Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);
        w.press(s.view, 100.0f, 250.0f);
        float y = 250.0f;
        for (int i = 1; i <= 8; ++i)
        {
            y -= 2.0f * (float)i;
            w.move(s.view, 100.0f, y);
        }
        const dil::EventPoint* p = dil::point_by_id(1);
        if (p)
        {
            // dx/dt of the quadratic through those points, at the last one.
            const float want = -(2.0f * 8.0f + 1.0f) * 60.0f;
            near_rel(p->velocity.y, want, 0.03f, "a drag that accelerates reads its end speed");
        }
        w.release(s.view, 100.0f, y);
    }

    // A finger that stopped for longer than Android's 40 ms leaves nothing to
    // throw, however fast it was going before the pause.
    {
        World    w;
        Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);
        w.press(s.view, 100.0f, 250.0f);
        for (int i = 1; i <= 8; ++i)
            w.move(s.view, 100.0f, 250.0f - 10.0f * (float)i);
        w.idle(s.view, 6);   // 100 ms with the finger down and still
        w.move(s.view, 100.0f, 170.0f);
        const dil::EventPoint* p = dil::point_by_id(1);
        if (p)
            near_abs(p->velocity.y, 0.0f, 1.0f, "a rested finger has no speed");
        w.release(s.view, 100.0f, 170.0f);
        w.idle(s.view, 4);
        check(!s.view.moving(), "a rested finger throws nothing");
    }
}

//-----------------------------------------------------------------------------
// What a ScrollView does with it
//-----------------------------------------------------------------------------

DIL_TEST(Scroll, coast)
{
    // Dragged up at a steady 600 px a second and let go: the content carries
    // on exactly as far as the curve says, and for as long as it says.
    World    w;
    Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);

    w.press(s.view, 100.0f, 250.0f);
    for (int i = 1; i <= 12; ++i)
        w.move(s.view, 100.0f, 250.0f - 10.0f * (float)i);
    const float dragged_to = s.offset();
    check(dragged_to > 100.0f, "the drag itself moved the content");

    w.release(s.view, 100.0f, 120.0f);   // still moving as it lifts
    check(s.view.flicking_v(), "letting go leaves it coasting");

    const float want_dist = dil::fling::distance(600.0f, 1.0f);
    const float want_secs = dil::fling::duration(600.0f, 1.0f);

    const int frames = settle(w, s.view, s.view);
    near_rel(s.offset() - dragged_to, want_dist, 0.05f, "the coast goes the curve's distance");
    near_rel((float)frames / 60.0f, want_secs, 0.15f, "the coast lasts the curve's time");
    check(!s.view.moving(), "it comes to rest");

    // Most of it is over early: that is the shape of the curve, not a
    // constant deceleration.
    World    w2;
    Scroller s2(w2, 200.0f, 300.0f, 200.0f, 4000.0f);
    w2.press(s2.view, 100.0f, 250.0f);
    for (int i = 1; i <= 12; ++i)
        w2.move(s2.view, 100.0f, 250.0f - 20.0f * (float)i);
    const float from = s2.offset();
    w2.release(s2.view, 100.0f, -10.0f);   // still moving as it lifts
    const float total = dil::fling::distance(1200.0f, 1.0f);
    w2.idle(s2.view, (int)(dil::fling::duration(1200.0f, 1.0f) * 60.0f * 0.25f));
    const float quarter = s2.offset() - from;
    check(quarter > total * 0.5f,
          "a quarter of the time covers more than half the distance");
}

DIL_TEST(Scroll, limits)
{
    // Under ViewConfiguration's 50 dp a second, a lift is not a throw.
    World    w;
    Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);
    w.press(s.view, 100.0f, 250.0f);
    float y = 250.0f;
    for (int i = 1; i <= 40; ++i)
    {
        y -= 0.5f;   // 30 px a second
        w.move(s.view, 100.0f, y);
    }
    const float dragged_to = s.offset();
    check(dragged_to > 8.0f, "the slow drag still moved the content");
    w.release(s.view, 100.0f, y);
    check(!s.view.flicking_v(), "too slow to be a throw");
    w.idle(s.view, 10);
    near_abs(s.offset(), dragged_to, 0.01f, "and it stays where the finger left it");

    // A press stops a coast where it stands.
    World    w2;
    Scroller s2(w2, 200.0f, 300.0f, 200.0f, 4000.0f);
    w2.press(s2.view, 100.0f, 250.0f);
    for (int i = 1; i <= 12; ++i)
        w2.move(s2.view, 100.0f, 250.0f - 20.0f * (float)i);
    w2.release(s2.view, 100.0f, -10.0f);
    w2.idle(s2.view, 6);
    check(s2.view.flicking_v(), "still coasting");
    const float caught = s2.offset();
    w2.press(s2.view, 100.0f, 150.0f);
    check(!s2.view.flicking_v(), "a finger down stops the coast");
    w2.idle(s2.view, 10);
    near_abs(s2.offset(), caught, 0.01f, "and it stays caught");
}

//-----------------------------------------------------------------------------
// Whose gesture it is
//-----------------------------------------------------------------------------

DIL_TEST(Scroll, arbitration)
{
    // A list that only scrolls up and down does not take a drag that is going
    // mostly sideways, however far past the slop it is.
    World    w;
    Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);

    w.press(s.view, 100.0f, 250.0f);
    w.move(s.view, 140.0f, 235.0f);   // 40 across, 15 along
    check(!s.view.dragging(), "sideways leads: the list keeps out of it");
    near_abs(s.offset(), 0.0f, 0.01f, "and the content has not moved");

    w.move(s.view, 140.0f, 215.0f);   // 40 across, 35 along: still sideways
    check(!s.view.dragging(), "still sideways");

    // Round it comes: once the along-axis leads, the list takes the drag.
    w.move(s.view, 140.0f, 185.0f);   // 40 across, 65 along
    check(s.view.dragging(), "along leads: the list takes it");
    w.move(s.view, 140.0f, 165.0f);
    near_abs(s.offset(), 20.0f, 0.01f, "and moves from there, not from the press");
    w.release(s.view, 140.0f, 165.0f);

    // A plain drag along the axis is unaffected.
    World    w2;
    Scroller s2(w2, 200.0f, 300.0f, 200.0f, 2000.0f);
    w2.press(s2.view, 100.0f, 250.0f);
    w2.move(s2.view, 100.0f, 235.0f);
    check(s2.view.dragging(), "straight along still starts at the slop");
    w2.release(s2.view, 100.0f, 235.0f);
}

//-----------------------------------------------------------------------------
// Past the ends, and the frame rate (review 2026-11-02)
//-----------------------------------------------------------------------------

namespace {

// Presses at y and moves 30 px down, past the drag threshold: the move that
// starts the drag does not move the content, so from here on the content
// follows the finger.
void start_drag(World& w, Scroller& s, float& y)
{
    w.press(s.view, 100.0f, y);
    y += 30.0f;
    w.move(s.view, 100.0f, y);
}

// Pulled 100 px of finger past the start (50 shown), held until the finger has
// no speed, let go, and `secs` of spring back at `hz`: where it is then.
float spring_at(float hz, float secs)
{
    World w;
    w.c.dt = 1.0f / hz;
    Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);
    float y = 100.0f;
    start_drag(w, s, y);
    for (int i = 0; i < 10; ++i)
    {
        y += 10.0f;
        w.move(s.view, 100.0f, y);
    }
    w.idle(s.view, (int)(hz * 0.1f));   // rested: nothing to throw
    w.release(s.view, 100.0f, y);       // its frame is the spring's first step
    w.idle(s.view, (int)lroundf(secs * hz) - 1);
    return s.offset();
}

// Thrown at 1200 px a second towards the end of content 150 px longer than the
// view, from 120 px in: the furthest the bounce goes past the end, at `hz`.
float bounce_peak(float hz)
{
    World w;
    w.c.dt = 1.0f / hz;
    Scroller s(w, 200.0f, 300.0f, 200.0f, 450.0f);
    float y = 250.0f;
    w.press(s.view, 100.0f, y);
    y -= 30.0f;
    w.move(s.view, 100.0f, y);   // the drag starts
    const int steps = (int)(hz * 0.1f);
    for (int i = 0; i < steps; ++i)
    {
        y -= 1200.0f / hz;
        w.move(s.view, 100.0f, y);
    }
    // Still moving as it lifts: a lift where the last move was is a stop the
    // velocity tracker hears, a frame long -- twice as long at 60 Hz as at 120.
    w.release(s.view, 100.0f, y - 1200.0f / hz);
    float peak = s.offset();
    for (int i = 0; i < (int)(hz * 2.0f) && s.view.moving(); ++i)
    {
        w.frame(s.view);
        peak = fmaxf(peak, s.offset());
    }
    return peak - s.view.max_offset();
}

} // namespace

DIL_TEST(Scroll, spring_back_is_the_same_at_any_frame_rate)
{
    // The spring was a per-frame step, (bound - pos) * 10 * dt, so it came
    // back faster at 30 Hz and slower at 120 than at 60. An exponential now,
    // the one the 60 Hz steps made.
    const float at60  = spring_at(60.0f, 0.1f);
    const float at120 = spring_at(120.0f, 0.1f);
    const float at30  = spring_at(30.0f, 0.1f);
    near_abs(at60, -50.0f * expf(-1.09393f), 0.05f, "60 Hz: as the old steps were");
    near_rel(at120, at60, 0.005f, "120 Hz: the same curve");
    near_rel(at30, at60, 0.005f, "30 Hz: the same curve");
}

DIL_TEST(Scroll, a_bounce_is_the_same_at_any_frame_rate)
{
    // A fling into the end bounces past it by what its speed carries, v / 18,
    // whatever the frames: the handover braked only the part of its step
    // after the curve crossed the end, and the brake an exact exponential.
    const float at60  = bounce_peak(60.0f);
    const float at120 = bounce_peak(120.0f);
    check(at60 > 5.0f, "the throw bounces past the end");
    near_rel(at120, at60, 0.005f, "120 Hz bounces as far as 60");
}

DIL_TEST(Scroll, a_late_frame_does_not_slow_the_coast)
{
    // Coasting, one frame comes 150 ms late (a stall while rows load). The
    // coast summed dt held to 1/30 s and fell 117 ms behind its curve for
    // good; on the frame clock it is where the curve says.
    float where[2] = {};
    for (int stall = 0; stall < 2; ++stall)
    {
        World    w;
        Scroller s(w, 200.0f, 300.0f, 200.0f, 6000.0f);
        float    y = 280.0f;
        w.press(s.view, 100.0f, y);
        for (int i = 1; i <= 12; ++i)
            w.move(s.view, 100.0f, y - 20.0f * (float)i);
        w.release(s.view, 100.0f, y - 240.0f);
        w.idle(s.view, 5);
        if (stall)
        {
            w.c.dt = 0.15f;
            w.frame(s.view);
            w.c.dt = 1.0f / 60.0f;
        }
        else
            w.idle(s.view, 9);
        w.idle(s.view, 4);
        check(s.view.flicking_v(), "still coasting");
        where[stall] = s.offset();
    }
    near_abs(where[1], where[0], 1.0f, "after the late frame, where the curve is at that time");
}

DIL_TEST(Scroll, a_throw_from_past_the_start_carries_in)
{
    // Pulled out past the start, then flicked hard back in: OverScroller's
    // startAfterEdge() flings it on into the content. It only sprang back.
    World    w;
    Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);
    float    y = 100.0f;
    start_drag(w, s, y);
    for (int i = 0; i < 20; ++i)
    {
        y += 10.0f;
        w.move(s.view, 100.0f, y);
    }
    near_abs(s.offset(), -100.0f, 0.01f, "200 px of finger: 100 past the start");
    w.idle(s.view, 6);
    for (int i = 0; i < 4; ++i)
    {
        y -= 20.0f;   // 1200 px a second back in
        w.move(s.view, 100.0f, y);
    }
    near_abs(s.offset(), -60.0f, 0.01f, "80 px back in: 40 of the stretch");
    w.release(s.view, 100.0f, y - 20.0f);   // still moving as it lifts
    settle(w, s.view, s.view);
    check(s.offset() > 100.0f, "the throw went on into the content (offset " + std::to_string(s.offset()) + ")");

    // A throw too slight to get past the bound just springs back.
    World    w2;
    Scroller s2(w2, 200.0f, 300.0f, 200.0f, 2000.0f);
    float    y2 = 100.0f;
    start_drag(w2, s2, y2);
    for (int i = 0; i < 20; ++i)
    {
        y2 += 10.0f;
        w2.move(s2.view, 100.0f, y2);
    }
    w2.idle(s2.view, 6);
    for (int i = 0; i < 4; ++i)
    {
        y2 -= 1.5f;   // 90 px a second
        w2.move(s2.view, 100.0f, y2);
    }
    w2.release(s2.view, 100.0f, y2);
    settle(w2, s2.view, s2.view);
    near_abs(s2.offset(), 0.0f, 0.01f, "a slight one springs back to the start");
}

DIL_TEST(Scroll, a_stretch_gives_back_what_it_took)
{
    // Pulled 100 px of finger past the start (50 shown) and pushed back 100:
    // at the start again. Only the way out was resisted, so it reached the
    // start halfway back and scrolled 50 px into the content.
    World    w;
    Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);
    float    y = 100.0f;
    start_drag(w, s, y);
    for (int i = 0; i < 10; ++i)
    {
        y += 10.0f;
        w.move(s.view, 100.0f, y);
    }
    near_abs(s.offset(), -50.0f, 0.01f, "pulled out: half the finger's way");
    for (int i = 0; i < 10; ++i)
    {
        y -= 10.0f;
        w.move(s.view, 100.0f, y);
    }
    near_abs(s.offset(), 0.0f, 0.01f, "pushed back as far: at the start");

    // One move that crosses the bound is stretched only for its part past it.
    for (int i = 0; i < 2; ++i)
    {
        y -= 10.0f;
        w.move(s.view, 100.0f, y);
    }
    near_abs(s.offset(), 20.0f, 0.01f, "20 px into the content");
    y += 60.0f;
    w.move(s.view, 100.0f, y);
    near_abs(s.offset(), -20.0f, 0.01f, "60 px back: 20 to the start, then 40 at half");
    w.release(s.view, 100.0f, y);
}

DIL_TEST(Scroll, the_bar_shortens_past_an_end)
{
    // The visual area: pulled past an end, the handle
    // shortens against it (down to minimumSize). It kept its length.
    World          w;
    Scroller       s(w, 200.0f, 300.0f, 200.0f, 600.0f);   // half the content shows
    dil::ScrollBar bar;
    dil::Rectangle handle;
    bar.content_item = &handle;
    bar.attach_to(s.view, true);
    lay_out(s.view, w.c, dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f });
    const float rest_y = handle.frame.y, rest_h = handle.frame.h;
    check(rest_h > 0.0f, "the handle has a length");

    float y = 100.0f;
    start_drag(w, s, y);
    for (int i = 0; i < 10; ++i)
    {
        y += 10.0f;
        w.move(s.view, 100.0f, y);
    }
    near_abs(s.offset(), -50.0f, 0.01f, "50 px past the start");
    lay_out(s.view, w.c, dil::Rect{ 0.0f, 0.0f, 200.0f, 300.0f });
    // size 0.5, position -50 / 600: the visual size 0.5 - 1/12.
    near_rel(handle.frame.h, rest_h * (0.5f - 50.0f / 600.0f) / 0.5f, 0.01f, "shorter by the overshoot");
    near_abs(handle.frame.y, rest_y, 0.01f, "still at the start of the track");
    w.release(s.view, 100.0f, y);
}

// A quick pull that brakes before the lift (an app's profiles list,
// 2026-11-02): the hand stops at the end of its reach, the quadratic through
// those points bends back past the last one, and its slope there pointed the
// other way -- a pull down read as a throw up. Past the start that is an
// inward throw, which carries on into the content (a_throw_from_past_the_start_
// carries_in), so the list ricocheted off its top and scrolled down.
DIL_TEST(Scroll, a_pull_that_brakes_is_not_thrown_back)
{
    static const float kSteps[] = { 80.0f, 80.0f, 70.0f, 50.0f, 24.0f, 8.0f, 2.0f };

    World    w;
    Scroller s(w, 200.0f, 300.0f, 200.0f, 2000.0f);
    float    y = 100.0f;
    start_drag(w, s, y);
    for (float d : kSteps)
    {
        y += d;
        w.move(s.view, 100.0f, y);
    }
    const dil::EventPoint* p = dil::point_by_id(1);
    if (p)
        check(p->velocity.y >= 0.0f, "a pull down never reads as a throw up (vy " + std::to_string(p->velocity.y) + ")");
    check(s.offset() < 0.0f, "pulled out past the start");
    w.release(s.view, 100.0f, y);
    float most = s.offset();
    for (int i = 0; i < 300 && s.view.moving(); ++i)
    {
        w.frame(s.view);
        most = fmaxf(most, s.offset());
    }
    near_abs(s.offset(), 0.0f, 0.01f, "it springs back to the start");
    check(most <= 0.01f, "and no further: never into the content (reached " + std::to_string(most) + ")");

    // Mid-list, the same braking drag is not thrown backwards.
    World    w2;
    Scroller s2(w2, 200.0f, 300.0f, 200.0f, 2000.0f);
    s2.view.set_offset(1000.0f);   // a long way from either end
    float y2 = 100.0f;
    start_drag(w2, s2, y2);
    for (float d : kSteps)
    {
        y2 += d;
        w2.move(s2.view, 100.0f, y2);
    }
    const float let_go = s2.offset();
    w2.release(s2.view, 100.0f, y2);
    float high = let_go;
    for (int i = 0; i < 300 && s2.view.moving(); ++i)
    {
        w2.frame(s2.view);
        high = fmaxf(high, s2.offset());
    }
    check(high <= let_go + 0.01f, "a pull down never carries the content up (from " + std::to_string(let_go) +
                                      " to " + std::to_string(high) + ")");
}
