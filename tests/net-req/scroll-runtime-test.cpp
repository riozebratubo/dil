// Checks the Android scroll physics: the fling curve itself, the velocity the
// tracker hands it, how far a ScrollView actually coasts, and which gesture a
// flickable takes when a finger goes off at an angle.
//
//   tests\net-req\runtime-test.ps1 -Name scroll-runtime-test
//
// Everything is at scale 1 unless a case says otherwise, so a dp is a px and
// the drag threshold is 8 px. A frame is a sixtieth of a second on a clock the
// test owns.
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_fling.h"

#include <math.h>
#include <stdio.h>

#include <string>
#include <vector>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

// Within `tol` as a share of what was wanted.
void near_rel(float got, float want, float tol, const std::string& what)
{
    ++checks;
    const float slack = fabsf(want) * tol;
    if (fabsf(got - want) <= slack)
        return;
    ++failures;
    printf("FAIL %s: got %.3f, want %.3f +/- %.3f\n", what.c_str(), (double)got,
           (double)want, (double)slack);
}

void near_abs(float got, float want, float tol, const std::string& what)
{
    ++checks;
    if (fabsf(got - want) <= tol)
        return;
    ++failures;
    printf("FAIL %s: got %.3f, want %.3f +/- %.3f\n", what.c_str(), (double)got,
           (double)want, (double)tol);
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

//-----------------------------------------------------------------------------
// The curve itself
//-----------------------------------------------------------------------------
//
// The numbers on the right are what android.widget.OverScroller's formulas
// come to for the same velocity and density, worked out separately.

void test_curve()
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

void test_velocity()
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

void test_coast()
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

void test_limits()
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

void test_arbitration()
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

} // namespace

int main()
{
    test_curve();
    test_velocity();
    test_coast();
    test_limits();
    test_arbitration();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
