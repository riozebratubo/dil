// Checks v8's animation runtime -- every easing curve, and the animation
// elements' clock: passes, loops, groups, leftovers, signals, stop, pause,
// complete -- ported onto dil/test. Same checks as
// anim-elements-test.cpp; each top-level section is now its own registered
// test instead of a line in one hand-rolled tally.
//
//   tests\runtime-anim-states\anim-elements-dtest.ps1
//
// The curves are compared with what the reference itself draws, measured by
// the converter's golden tool into golden_easing.h. Bezier curves are compared with
// plain bisection.
//
// This suite defines its own want_next_frame/want_frame_at/want_frame_in (the
// last test below reads what they were asked), so it links neither dil.cpp
// nor dil_test_host.cpp -- either would collide with them -- and needs
// neither dil_test_loop.cpp nor dil_after.cpp, since nothing here uses
// TRY_VERIFY/TRY_COMPARE.
#include "dil/test/dil_test.h"

#include "dil/runtime/dil_anim.h"

#include <math.h>
#include <string>
#include <vector>

namespace {

void near(double got, double want, double tol, const char* what)
{
    char buf[256];
    snprintf(buf, sizeof(buf), "%s (got %.5f, want %.5f)", what, got, want);
    EXPECT2(fabs(got - want) <= tol, buf);
}

// ---- the curves, as it draws them -------------------------------------------
//
// the converter's golden tool measured the easing for every curve and
// three settings at 201 points; golden_easing.h is that table -- numbers
// from the reference, not the code.
#include "golden_easing.h"

#include <string.h>

struct Opts { double a = 1.0, p = 0.3, o = 1.70158; };

int ref_curve(const char* name)
{
    for (int i = 0; i < (int)(sizeof(kRefCurves) / sizeof(kRefCurves[0])); ++i)
        if (strcmp(kRefCurves[i], name) == 0)
            return i;
    return -1;
}

// the value for a curve at the default settings, at a point of the table.
double ref_at(const char* name, double t)
{
    return kRefEasing[ref_curve(name)][0][(int)lround(t * kRefEasingSteps)];
}

double bezier_ref(double x0, double y0, double x1, double y1, double x2, double y2, double x3,
                  double y3, double u)
{
    auto bx = [&](double t) {
        const double m = 1 - t;
        return m * m * m * x0 + 3 * m * m * t * x1 + 3 * m * t * t * x2 + t * t * t * x3;
    };
    auto by = [&](double t) {
        const double m = 1 - t;
        return m * m * m * y0 + 3 * m * m * t * y1 + 3 * m * t * t * y2 + t * t * t * y3;
    };
    double lo = 0, hi = 1;
    for (int i = 0; i < 80; ++i)
    {
        const double mid = (lo + hi) / 2;
        (bx(mid) < u ? lo : hi) = mid;
    }
    return by((lo + hi) / 2);
}

// ---- a pretend component ----------------------------------------------------------

struct Target
{
    float v[4] = {};
    int   writes = 0;
};

void write1(void* self, const float* v) { auto* t = (Target*)self; t->v[0] = v[0]; ++t->writes; }
void read1(void* self, float* v)        { v[0] = ((Target*)self)->v[0]; }
void write4(void* self, const float* v) { auto* t = (Target*)self; for (int i = 0; i < 4; ++i) t->v[i] = v[i]; ++t->writes; }
void read4(void* self, float* v)        { for (int i = 0; i < 4; ++i) v[i] = ((Target*)self)->v[i]; }

const dil::AnimProp kOne[]  = { { &write1, &read1 } };
const dil::AnimProp kFour[] = { { &write4, &read4 } };

std::string said;
void on_started(void* ctx)  { said += std::string((const char*)ctx) + ":started "; }
void on_stopped(void* ctx)  { said += std::string((const char*)ctx) + ":stopped "; }
void on_finished(void* ctx) { said += std::string((const char*)ctx) + ":finished "; }

void listen(dil::Animation& a, const char* name)
{
    a.on_started = &on_started;   a.started_ctx  = (void*)name;
    a.on_stopped = &on_stopped;   a.stopped_ctx  = (void*)name;
    a.on_finished = &on_finished; a.finished_ctx = (void*)name;
}

int counter = 0;
void bump(void*) { ++counter; }

const float kDt = 0.016f;

} // namespace

DIL_TEST(AnimElements, easing_curves_match_the_table)
{
    using E = dil::Easing;
    struct Named { E e; const char* name; };
    const Named kAll[] = {
        { E::Linear, "Linear" },
        { E::InQuad, "InQuad" }, { E::OutQuad, "OutQuad" }, { E::InOutQuad, "InOutQuad" }, { E::OutInQuad, "OutInQuad" },
        { E::InCubic, "InCubic" }, { E::OutCubic, "OutCubic" }, { E::InOutCubic, "InOutCubic" }, { E::OutInCubic, "OutInCubic" },
        { E::InQuart, "InQuart" }, { E::OutQuart, "OutQuart" }, { E::InOutQuart, "InOutQuart" }, { E::OutInQuart, "OutInQuart" },
        { E::InQuint, "InQuint" }, { E::OutQuint, "OutQuint" }, { E::InOutQuint, "InOutQuint" }, { E::OutInQuint, "OutInQuint" },
        { E::InSine, "InSine" }, { E::OutSine, "OutSine" }, { E::InOutSine, "InOutSine" }, { E::OutInSine, "OutInSine" },
        { E::InExpo, "InExpo" }, { E::OutExpo, "OutExpo" }, { E::InOutExpo, "InOutExpo" }, { E::OutInExpo, "OutInExpo" },
        { E::InCirc, "InCirc" }, { E::OutCirc, "OutCirc" }, { E::InOutCirc, "InOutCirc" }, { E::OutInCirc, "OutInCirc" },
        { E::InElastic, "InElastic" }, { E::OutElastic, "OutElastic" }, { E::InOutElastic, "InOutElastic" }, { E::OutInElastic, "OutInElastic" },
        { E::InBack, "InBack" }, { E::OutBack, "OutBack" }, { E::InOutBack, "InOutBack" }, { E::OutInBack, "OutInBack" },
        { E::InBounce, "InBounce" }, { E::OutBounce, "OutBounce" }, { E::InOutBounce, "InOutBounce" }, { E::OutInBounce, "OutInBounce" },
        { E::InCurve, "InCurve" }, { E::OutCurve, "OutCurve" }, { E::SineCurve, "SineCurve" }, { E::CosineCurve, "CosineCurve" },
    };
    const Opts kOpts[] = { Opts{}, Opts{ 1.6, 0.45, 3.0 }, Opts{ 0.5, 0.2, 0.5 } };

    for (const Named& n : kAll)
        for (const Opts& k : kOpts)
        {
            dil::EasingCurve c(n.e, (float)k.a, (float)k.p, (float)k.o);
            double worst = 0.0;
            const int    curve = ref_curve(n.name);
            const int    opt   = (int)(&k - kOpts);
            for (int i = 0; i <= kRefEasingSteps; ++i)
            {
                const double t   = i / (double)kRefEasingSteps;
                const double got = dil::ease(c, (float)t);
                const double err = fabs(got - kRefEasing[curve][opt][i]);
                if (err > worst) worst = err;
            }
            char what[160];
            snprintf(what, sizeof(what), "%s (a %.2f p %.2f o %.2f) within 2e-4 of the table's (worst %.2e)",
                     n.name, k.a, k.p, k.o, worst);
            EXPECT2(worst < 2e-4, what);
        }

    // Ends: every curve starts at 0 and ends at 1, and clamps outside.
    for (const Named& n : kAll)
    {
        char what[120];
        // SineCurve and CosineCurve are a whole wave: they come back.
        const bool wave = n.e == E::SineCurve || n.e == E::CosineCurve;
        snprintf(what, sizeof(what), "%s is 0 at 0 and 1 at 1", n.name);
        if (!wave)
            EXPECT2(fabs(dil::ease(n.e, 0.0f)) < 1e-3f && fabs(dil::ease(n.e, 1.0f) - 1.0f) < 1e-3f, what);
        snprintf(what, sizeof(what), "%s clamps progress outside 0..1", n.name);
        EXPECT2(dil::ease(n.e, -1.0f) == dil::ease(n.e, 0.0f) && dil::ease(n.e, 2.0f) == dil::ease(n.e, 1.0f), what);
    }

    near(dil::ease(E::SineCurve, 0.0f), 0, 1e-5, "SineCurve starts at 0");
    near(dil::ease(E::SineCurve, 0.5f), 1, 1e-5, "SineCurve is 1 half way");
    near(dil::ease(E::SineCurve, 1.0f), 0, 1e-5, "SineCurve comes back to 0");
    near(dil::ease(E::CosineCurve, 0.0f), 0.5, 1e-5, "CosineCurve starts at 0.5");

    // A negative amplitude, period or overshoot draws the default's line, as
    // an easing curve does (it was used as written: a Back that never dipped, a
    // Bounce through the floor).
    for (float t : { 0.1f, 0.33f, 0.5f, 0.77f, 0.95f })
    {
        for (E e : { E::InBack, E::OutBack, E::InOutBack, E::OutInBack })
            near(dil::ease(dil::EasingCurve(e, 1, 0.3f, -2.0f), t), dil::ease(e, t), 1e-6, "negative overshoot is the default");
        for (E e : { E::InBounce, E::OutBounce, E::InOutBounce, E::OutInBounce, E::InElastic, E::OutInElastic })
            near(dil::ease(dil::EasingCurve(e, -0.5f, 0.3f, 1.70158f), t), dil::ease(e, t), 1e-6, "negative amplitude is the default");
        for (E e : { E::InElastic, E::OutElastic, E::InOutElastic, E::OutInElastic })
            near(dil::ease(dil::EasingCurve(e, 1, -0.8f, 1.70158f), t), dil::ease(e, t), 1e-6, "negative period is the default");
    }

    // CSS's cubic-bezier() and the multi-segment bezierCurve.
    static const float kCss[] = { 0.68f, -0.55f, 0.27f, 1.55f };
    dil::EasingCurve css(E::CubicBezier, 1, 0.3f, 1.7f, kCss, 4);
    static const float kTwo[] = { 0.2f, 0.0f, 0.3f, 0.6f, 0.5f, 0.5f,
                                  0.7f, 0.4f, 0.8f, 1.0f, 1.0f, 1.0f };
    dil::EasingCurve two(E::Bezier, 1, 0.3f, 1.7f, kTwo, 12);
    double w_css = 0, w_two = 0;
    for (int i = 0; i <= 1000; ++i)
    {
        const double t = i / 1000.0;
        w_css = fmax(w_css, fabs(dil::ease(css, (float)t) - bezier_ref(0, 0, 0.68, -0.55, 0.27, 1.55, 1, 1, (float)t)));
        const double r = t <= 0.5 ? bezier_ref(0, 0, 0.2, 0, 0.3, 0.6, 0.5, 0.5, (float)t)
                                  : bezier_ref(0.5, 0.5, 0.7, 0.4, 0.8, 1.0, 1, 1, (float)t);
        w_two = fmax(w_two, fabs(dil::ease(two, (float)t) - r));
    }
    char what[120];
    snprintf(what, sizeof(what), "cubic-bezier(0.68, -0.55, 0.27, 1.55) within 1e-4 (worst %.2e)", w_css);
    EXPECT2(w_css < 1e-4, what);
    snprintf(what, sizeof(what), "a two-segment bezierCurve within 1e-4 (worst %.2e)", w_two);
    EXPECT2(w_two < 1e-4, what);

    near(dil::ease(E::Ease, 0.5f), bezier_ref(0, 0, 0.25, 0.1, 0.25, 1, 1, 1, 0.5), 1e-4, "CSS ease at 0.5");
}

DIL_TEST(AnimElements, number_animation)
{
    Target t;
    dil::NumberAnimation a;
    a.set_props(kOne, 1, &t);
    a.from = 0; a.has_from = true;
    a.to = 100; a.has_to = true;
    a.ms = 1000;
    listen(a, "a");
    said.clear();

    a.start();
    EXPECT2(a.running(), "running as soon as it is started");
    EXPECT2(!a.tick(kDt, false) && t.writes == 0, "nothing before the component has settled");
    EXPECT2(said.empty(), "not started before it has settled");
    a.tick(kDt, true);
    near(t.v[0], 1.6, 1e-3, "one frame in, linear, 16 ms of 1000 from 0 to 100");
    EXPECT2(said == "a:started ", "started said at the first frame");
    for (int i = 0; i < 60; ++i) a.tick(kDt, true);
    near(t.v[0], 61 * 1.6, 1e-2, "61 frames in");
    for (int i = 0; i < 100; ++i) a.tick(kDt, true);
    EXPECT2(!a.running(), "stopped at its end");
    EXPECT2(t.v[0] == 100.0f, "exactly `to` at the end");
    EXPECT2(said == "a:started a:stopped a:finished ", "stopped then finished, once each");

    // `from` unwritten: wherever the property is.
    Target u; u.v[0] = 40;
    dil::NumberAnimation b;
    b.set_props(kOne, 1, &u);
    b.to = 50; b.has_to = true; b.ms = 100;
    b.start();
    b.tick(0.05f, true);
    near(u.v[0], 45, 1e-3, "no `from`: starts where the property is");

    // Easing through the element.
    Target e;
    dil::NumberAnimation c;
    c.set_props(kOne, 1, &e);
    c.from = 0; c.has_from = true; c.to = 1; c.has_to = true; c.ms = 1000;
    c.easing = dil::EasingCurve(dil::Easing::InOutQuad);
    c.start();
    c.tick(0.25f, true);
    near(e.v[0], ref_at("InOutQuad", 0.25), 1e-4, "InOutQuad a quarter of the way");

    // Loops, and one that never ends.
    Target l;
    dil::NumberAnimation d;
    d.set_props(kOne, 1, &l);
    d.from = 0; d.has_from = true; d.to = 10; d.has_to = true; d.ms = 100; d.loops = 3;
    d.start();
    d.tick(0.25f, true);
    near(l.v[0], 5, 1e-3, "loop 3 of 3, half way, from a 250 ms frame");
    EXPECT2(d.running(), "still going in its last loop");
    d.tick(0.06f, true);
    EXPECT2(!d.running() && l.v[0] == 10, "done after three loops");
    d.loops = -2;
    d.start();
    for (int i = 0; i < 1000; ++i) d.tick(kDt, true);
    EXPECT2(d.running(), "Animation.Infinite keeps going");

    // loops: 0 does nothing.
    Target z; z.v[0] = 7;
    dil::NumberAnimation n0;
    n0.set_props(kOne, 1, &z);
    n0.to = 1; n0.has_to = true; n0.loops = 0;
    n0.start();
    n0.tick(kDt, true);
    EXPECT2(!n0.running() && z.v[0] == 7 && z.writes == 0, "loops: 0 ends at once and writes nothing");
}

DIL_TEST(AnimElements, control_stop_pause_complete_restart)
{
    Target t;
    dil::NumberAnimation a;
    a.set_props(kOne, 1, &t);
    a.from = 0; a.has_from = true; a.to = 100; a.has_to = true; a.ms = 1000;
    listen(a, "a");

    // stop() mid-way: stays where it got to, says stopped, not finished.
    said.clear();
    a.start();
    a.tick(0.5f, true);
    a.stop();
    EXPECT2(!a.running(), "stop() stops at once");
    EXPECT2(said == "a:started ", "stopped is said at the next frame, not inside stop()");
    a.tick(kDt, true);
    EXPECT2(said == "a:started a:stopped ", "stopped said, finished not");
    near(t.v[0], 50, 1e-3, "left where it was");

    // pause and resume.
    said.clear();
    a.start();
    a.tick(0.1f, true);
    a.pause();
    EXPECT2(a.paused() && a.running(), "paused is still running");
    for (int i = 0; i < 10; ++i) a.tick(0.1f, true);
    near(t.v[0], 10, 1e-3, "no time passes while paused");
    a.resume();
    a.tick(0.1f, true);
    near(t.v[0], 20, 1e-3, "resumed where it paused");

    // complete(): to the end at the next frame, finished.
    said.clear();
    a.complete();
    a.tick(kDt, true);
    EXPECT2(!a.running() && t.v[0] == 100, "complete() jumps to the end");
    EXPECT2(said == "a:stopped a:finished ", "complete() finishes");

    // restart(): from the beginning again.
    said.clear();
    a.start();
    a.tick(0.5f, true);
    a.restart();
    a.tick(0.1f, true);
    near(t.v[0], 10, 1e-3, "restart() begins again from `from`");
    EXPECT2(said == "a:started a:stopped a:started ", "restart() says stopped then started");

    // alwaysRunToEnd: stop() lets the loop that is running finish.
    Target r;
    dil::NumberAnimation b;
    b.set_props(kOne, 1, &r);
    b.from = 0; b.has_from = true; b.to = 10; b.has_to = true; b.ms = 100; b.loops = -2;
    b.always_run_to_end = true;
    listen(b, "b");
    said.clear();
    b.start();
    b.tick(0.23f, true);   // loop 3, 30 ms in
    b.stop();
    EXPECT2(b.running(), "alwaysRunToEnd: still running after stop()");
    b.tick(0.05f, true);
    EXPECT2(b.running(), "still in its loop");
    near(r.v[0], 8, 1e-3, "80 ms into its third loop");
    b.tick(0.05f, true);
    EXPECT2(!b.running() && r.v[0] == 10, "ends with the loop");
    EXPECT2(said == "b:started b:stopped ", "asked to stop: stopped, not finished");

    // A handler that stops the animation that started it.
    Target h;
    dil::NumberAnimation c;
    c.set_props(kOne, 1, &h);
    c.to = 1; c.has_to = true;
    static dil::NumberAnimation* self_stop = nullptr;
    self_stop = &c;
    c.on_started = [](void*) { self_stop->stop(); };
    c.start();
    c.tick(kDt, true);
    EXPECT2(!c.running() && h.writes == 0, "a started handler that stops it: nothing moves");

    // start() on a running animation does nothing.
    Target s;
    dil::NumberAnimation d;
    d.set_props(kOne, 1, &s);
    d.from = 0; d.has_from = true; d.to = 100; d.has_to = true; d.ms = 1000;
    d.start();
    d.tick(0.5f, true);
    d.start();
    d.tick(0.1f, true);
    near(s.v[0], 60, 1e-3, "start() while running changes nothing");
}

DIL_TEST(AnimElements, groups_sequence_and_parallel)
{
    // Sequence: 100 ms, a 50 ms pause, an action, 100 ms. One 200 ms frame
    // runs the first two and the action and half of the last.
    Target x, y;
    dil::SequentialAnimation seq;
    dil::NumberAnimation     one, two;
    dil::PauseAnimation      wait;
    dil::ScriptAction        act;
    one.set_props(kOne, 1, &x);
    one.from = 0; one.has_from = true; one.to = 1; one.has_to = true; one.ms = 100;
    two.set_props(kOne, 1, &y);
    two.from = 0; two.has_from = true; two.to = 1; two.has_to = true; two.ms = 100;
    wait.ms = 50;
    act.fn = &bump;
    seq.add(&one);
    seq.add(&wait);
    seq.add(&act);
    seq.add(&two);
    near(seq.duration(), 250, 1e-3, "a sequence lasts as long as its children");

    counter = 0;
    seq.start();
    seq.tick(0.2f, true);
    EXPECT2(x.v[0] == 1.0f, "sequence: the first child is done");
    EXPECT2(counter == 1, "sequence: the action ran once");
    near(y.v[0], 0.5, 1e-3, "sequence: 50 ms left over into the last child");
    seq.tick(0.06f, true);
    EXPECT2(!seq.running() && y.v[0] == 1.0f && counter == 1, "sequence: done after 250 ms, action once");

    // Looping a sequence runs the action once a loop.
    counter = 0;
    seq.loops = 3;
    seq.start();
    for (int i = 0; i < 100; ++i) seq.tick(kDt, true);
    EXPECT2(!seq.running() && counter == 3, "three loops, three actions");

    // Parallel: 100 ms and 300 ms. A 250 ms frame finishes the first.
    Target p, q;
    dil::ParallelAnimation par;
    dil::NumberAnimation   fast, slow;
    fast.set_props(kOne, 1, &p);
    fast.from = 0; fast.has_from = true; fast.to = 1; fast.has_to = true; fast.ms = 100;
    slow.set_props(kOne, 1, &q);
    slow.from = 0; slow.has_from = true; slow.to = 1; slow.has_to = true; slow.ms = 300;
    par.add(&fast);
    par.add(&slow);
    near(par.duration(), 300, 1e-3, "a parallel group lasts as long as its longest child");
    par.start();
    par.tick(0.25f, true);
    EXPECT2(p.v[0] == 1.0f, "parallel: the short child is done");
    near(q.v[0], 250.0 / 300.0, 1e-3, "parallel: the long one is 250 ms in");
    EXPECT2(par.running(), "parallel: running until the last child ends");

    // A parallel group inside a sequence hands on what its last child left.
    Target after;
    dil::SequentialAnimation outer;
    dil::NumberAnimation     tail;
    tail.set_props(kOne, 1, &after);
    tail.from = 0; tail.has_from = true; tail.to = 1; tail.has_to = true; tail.ms = 100;
    fast.loops = 2;   // 200 ms
    outer.add(&par);
    outer.add(&tail);
    outer.start();
    outer.tick(0.35f, true);
    near(after.v[0], 0.5, 1e-3, "300 ms parallel group, then 50 ms into what follows");
    EXPECT2(p.v[0] == 1.0f && q.v[0] == 1.0f, "both parallel children ended");
    fast.loops = 1;

    // A loop of actions takes no time: once a frame, and no hang.
    dil::SequentialAnimation spin;
    dil::ScriptAction        tick_act;
    tick_act.fn = &bump;
    spin.add(&tick_act);
    spin.loops = -2;
    counter = 0;
    spin.start();
    for (int i = 0; i < 5; ++i) spin.tick(kDt, true);
    EXPECT2(counter == 5, "an endless loop that takes no time runs once a frame");

    // A PropertyAction with loops: 0 inside a sequence is skipped.
    dil::SequentialAnimation skip;
    dil::PropertyAction      none;
    none.fn = &bump;
    none.loops = 0;
    skip.add(&none);
    counter = 0;
    skip.start();
    skip.tick(kDt, true);
    EXPECT2(counter == 0 && !skip.running(), "loops: 0 inside a sequence is passed over");

    // complete() on a sequence finishes every remaining child in order.
    Target c1, c2;
    dil::SequentialAnimation rest;
    dil::NumberAnimation     r1, r2;
    r1.set_props(kOne, 1, &c1);
    r1.from = 0; r1.has_from = true; r1.to = 5; r1.has_to = true; r1.ms = 100;
    r2.set_props(kOne, 1, &c2);
    r2.from = 0; r2.has_from = true; r2.to = 7; r2.has_to = true; r2.ms = 100;
    rest.add(&r1);
    rest.add(&r2);
    rest.start();
    rest.tick(0.05f, true);
    rest.complete();
    rest.tick(kDt, true);
    EXPECT2(c1.v[0] == 5 && c2.v[0] == 7 && !rest.running(), "complete() on a sequence ends every child");
}

DIL_TEST(AnimElements, rotation_colour_and_reversed)
{
    // Rotation: the direction picks the way round; the end is `to` exactly.
    struct Case { dil::RotationAnimation::Direction d; float from, to, half; const char* what; };
    const Case kCases[] = {
        { dil::RotationAnimation::Direction::Numerical,        350, 10,  180, "Numerical 350 -> 10 goes back through 180" },
        { dil::RotationAnimation::Direction::Shortest,         350, 10,  360, "Shortest 350 -> 10 goes through 360" },
        { dil::RotationAnimation::Direction::Clockwise,        90,  45,  247.5f, "Clockwise 90 -> 45 goes the long way up" },
        { dil::RotationAnimation::Direction::Counterclockwise, 10,  90,  -130, "Counterclockwise 10 -> 90 goes down" },
    };
    for (const Case& k : kCases)
    {
        Target t;
        dil::RotationAnimation r;
        r.set_props(kOne, 1, &t);
        r.from = k.from; r.has_from = true; r.to = k.to; r.has_to = true; r.ms = 100;
        r.direction = k.d;
        r.start();
        r.tick(0.05f, true);
        near(t.v[0], k.half, 1e-2, k.what);
        r.tick(0.06f, true);
        EXPECT2(t.v[0] == k.to, "a rotation ends at `to` exactly");
    }

    // Colour: premultiplied, so a fade in from transparent keeps its hue.
    Target c;
    dil::ColorAnimation col;
    col.set_props(kFour, 1, &c);
    col.from = dil::Color::rgba(0, 0, 0, 0); col.has_from = true;
    col.to   = dil::Color::rgba(255, 0, 0, 255); col.has_to = true;
    col.ms = 100;
    col.start();
    col.tick(0.05f, true);
    const dil::Color mid = dil::premul_join(c.v);
    EXPECT2(mid.v == dil::Color::rgba(255, 0, 0, 128).v, "transparent to red, half way: red at half alpha");

    // Backwards, as the reference plays a reversed transition: still from `from` to `to`,
    // along 1 - e(1 - t).
    Target b;
    dil::NumberAnimation back;
    back.set_props(kOne, 1, &b);
    back.from = 0; back.has_from = true; back.to = 100; back.has_to = true; back.ms = 100;
    back.easing = dil::EasingCurve(dil::Easing::InQuad);
    back.rewind(true);
    back.run(25);
    near(b.v[0], 100 * (1 - ref_at("InQuad", 0.75)), 1e-2, "backwards, a quarter in: 1 - e(3/4)");
    EXPECT2(back.run(80) >= 0 && b.v[0] == 100, "backwards ends at `to`");

    // A sequence backwards runs its children last to first.
    Target s1, s2;
    dil::SequentialAnimation seq;
    dil::NumberAnimation     a1, a2;
    a1.set_props(kOne, 1, &s1);
    a1.from = 0; a1.has_from = true; a1.to = 1; a1.has_to = true; a1.ms = 100;
    a2.set_props(kOne, 1, &s2);
    a2.from = 0; a2.has_from = true; a2.to = 1; a2.has_to = true; a2.ms = 100;
    seq.add(&a1);
    seq.add(&a2);
    seq.rewind(true);
    seq.run(50);
    EXPECT2(s2.writes > 0 && s1.writes == 0, "a sequence backwards starts with its last child");
}

// ---- stage 2: springs, smoothing, Behavior trees, spec options -------------------

namespace {

// What SpringAnimation and SmoothedAnimation did, measured by the converter's golden tool.
#include "golden_motion.h"

// The spring as an equation: e'' = -k e - c e', with the per-16 ms `spring`,
// `damping` and `mass` turned into rates a second that decay and turn per tick
// as those numbers say, integrated in 0.1 ms fourth-order Runge-Kutta steps --
// a check on the closed form the runtime uses, written independently of it. A
// speed cap stops the speed growing past it. A start from rest is half a tick
// ahead, as DIL's and the are.
struct OdeSpring
{
    double cur, vel = 0, to, k, c, cap;
    OdeSpring(double from, double target, double spring, double damping, double mass = 1, double maxv = 0)
        : cur(from), to(target), cap(maxv)
    {
        // A tick maps (offset, speed) linearly; its factors z, the roots of
        // z^2 - tr z + det, become the equation's roots log z / h.
        const double h = 0.016, det = fmax(1 - damping / mass, 1e-4), tr = 1 - h * spring / mass + det;
        const double disc = tr * tr / 4 - det;
        if (disc < 0)
        {
            const double lr = log(det) / (2 * h), th = acos(tr / (2 * sqrt(det))) / h;
            k = lr * lr + th * th;
            c = -2 * lr;
        }
        else
        {
            const double s1 = log(tr / 2 + sqrt(disc)) / h, s2 = log(tr / 2 - sqrt(disc)) / h;
            k = s1 * s2;
            c = -(s1 + s2);
        }
        advance(0.008);
    }
    double accel(double x, double v) const
    {
        const double a = -k * (x - to) - c * v;   // at the cap, nothing speeds it up further
        return cap > 0 && fabs(v) >= cap && a * v > 0 ? 0.0 : a;
    }
    void advance(double secs)
    {
        const int    n = (int)ceil(secs / 1e-4);
        const double h = secs / n;
        for (int i = 0; i < n; ++i)
        {
            const double x0 = cur, v0 = vel;
            const double k1x = v0,                 k1v = accel(x0, v0);
            const double k2x = v0 + 0.5 * h * k1v, k2v = accel(x0 + 0.5 * h * k1x, v0 + 0.5 * h * k1v);
            const double k3x = v0 + 0.5 * h * k2v, k3v = accel(x0 + 0.5 * h * k2x, v0 + 0.5 * h * k2v);
            const double k4x = v0 + h * k3v,       k4v = accel(x0 + h * k3x, v0 + h * k3v);
            cur = x0 + h / 6 * (k1x + 2 * k2x + 2 * k3x + k4x);
            vel = v0 + h / 6 * (k1v + 2 * k2v + 2 * k3v + k4v);
            if (cap > 0) vel = vel > cap ? cap : vel < -cap ? -cap : vel;
        }
    }
};

// A SpringAnimation's value after each `frame` seconds, until it rests or
// `limit` frames have gone.
std::vector<float> spring_trace(float from, float to, float spring, float damping, float frame, int limit,
                                float mass = 1, float maxv = 0, float eps = 0.01f)
{
    Target t;
    dil::SpringAnimation sp;
    sp.set_props(kOne, 1, &t);
    sp.from = from; sp.has_from = true; sp.to = to; sp.has_to = true;
    sp.spring = spring; sp.damping = damping; sp.mass = mass; sp.max_velocity = maxv; sp.epsilon = eps;
    sp.start();
    std::vector<float> out;
    for (int i = 0; i < limit && sp.running(); ++i)
    {
        sp.tick(frame, true);
        out.push_back(t.v[0]);
    }
    return out;
}

// A SmoothedAnimation from 20 to 180, the same way.
struct SmoothSpec { float vel, dur, met; };
std::vector<float> smooth_trace(const SmoothSpec& k, float frame, int limit)
{
    Target t;
    dil::SmoothedAnimation sm;
    sm.set_props(kOne, 1, &t);
    sm.from = 20; sm.has_from = true; sm.to = 180; sm.has_to = true;
    sm.velocity = k.vel; sm.max_ms = k.dur; sm.max_easing_ms = k.met;
    sm.start();
    std::vector<float> out;
    for (int i = 0; i < limit && sm.running(); ++i)
    {
        sm.tick(frame, true);
        out.push_back(t.v[0]);
    }
    return out;
}

} // namespace

DIL_TEST(AnimElements, springs_smoothing_and_behavior_trees)
{
    char what[200];

    // A spring at 16.6 ms frames against the equation, coming to rest on `to`.
    {
        const std::vector<float> got = spring_trace(0, 100, 2.0f, 0.2f, 0.0166f, 400, 1, 0, 0.25f);
        OdeSpring ode(0, 100, 2.0, 0.2);
        double    worst = 0, peak = 0;
        for (size_t i = 0; i + 1 < got.size(); ++i)   // the last frame snaps onto `to`
        {
            ode.advance(0.0166);
            worst = fmax(worst, fabs(got[i] - ode.cur));
            peak  = fmax(peak, got[i]);
        }
        snprintf(what, sizeof(what), "spring 2, damping 0.2 follows the spring's equation frame by frame (worst %.4f)", worst);
        EXPECT2(worst < 0.01, what);
        EXPECT2(got.size() < 400 && got.back() == 100.0f, "the spring comes to rest on `to`");
        EXPECT2(peak > 100.0, "lightly damped, it rings: past `to` and back");
    }

    // It feels like the reference's: spring 2, damping 0.2 overshoots by a tenth, peaking
    // about 320 ms in (SpringAnimation as the golden tool recorded it:
    // 10.1% at 319 ms).
    {
        const std::vector<float> got = spring_trace(0, 100, 2.0f, 0.2f, 0.001f, 4000);
        size_t top = 0;
        for (size_t i = 0; i < got.size(); ++i)
            top = got[i] > got[top] ? i : top;
        const double over = got[top] - 100.0, ms = (double)(top + 1);
        snprintf(what, sizeof(what), "spring 2, damping 0.2 overshoots like the table's (%.2f%% at %.0f ms)", over, ms);
        EXPECT2(fabs(over - 10.1) < 0.5 && fabs(ms - 320.0) < 25.0, what);
    }

    // Every frame rate traces the same motion.
    {
        const std::vector<float> fine   = spring_trace(0, 100, 2.0f, 0.2f, 0.004f, 3000);
        const std::vector<float> coarse = spring_trace(0, 100, 2.0f, 0.2f, 0.02f, 600);
        double worst = 0;
        for (size_t i = 0; i + 1 < coarse.size() && 5 * i + 5 < fine.size(); ++i)
            worst = fmax(worst, fabs(coarse[i] - fine[5 * i + 4]));
        snprintf(what, sizeof(what), "a spring at 4 ms and at 20 ms frames agree at every 20 ms (worst %.5f)", worst);
        EXPECT2(worst < 5e-3, what);
    }

    // Damping 1 does not overshoot.
    {
        const std::vector<float> got = spring_trace(0, 100, 2.0f, 1.0f, 0.016f, 600);
        float peak = 0;
        for (float x : got) peak = x > peak ? x : peak;
        EXPECT2(peak <= 100.0f && got.back() == 100.0f, "damping 1: it creeps onto `to` without passing it");
    }

    // Mass and a speed limit.
    {
        const std::vector<float> got = spring_trace(0, 300, 3.0f, 0.3f, 0.016f, 300, 2.5f, 400.0f);
        OdeSpring ode(0, 300, 3.0, 0.3, 2.5, 400.0);
        double    worst = 0, fastest = 0, prev = 0;
        for (size_t i = 0; i + 1 < got.size(); ++i)
        {
            ode.advance(0.016);
            worst   = fmax(worst, fabs(got[i] - ode.cur));
            fastest = fmax(fastest, fabs(got[i] - prev) / 0.016);
            prev    = got[i];
        }
        snprintf(what, sizeof(what), "a spring with mass 2.5 and velocity 400 follows the equation (worst %.4f)", worst);
        EXPECT2(worst < 0.05, what);
        snprintf(what, sizeof(what), "and its speed reaches the cap and never passes it (fastest %.2f)", fastest);
        EXPECT2(fastest <= 400.0 * 1.001 && fastest >= 400.0 * 0.99, what);
    }

    // Against the reference itself: the golden tool recorded SpringAnimation a
    // millisecond at a time. it moves once a 16 ms tick, so the motions are
    // compared where its ticks land.
    for (size_t s = 0; s < sizeof(kRefSprings) / sizeof(kRefSprings[0]); ++s)
    {
        const RefSpringCase&      k   = kRefSprings[s];
        const RefTrace&           q   = kRefSpringTraces[s];
        const std::vector<float> got = spring_trace(0, (float)k.dist, (float)k.spring, (float)k.damping, 0.001f,
                                                    q.n, (float)k.mass, 0, (float)k.epsilon);
        double worst = 0, top_q = 0, top_d = 0;
        for (int i = 15; i < q.n && i < (int)got.size(); i += 16)
            worst = fmax(worst, fabs(got[i] - q.v[i]));
        for (int i = 0; i < q.n; ++i)
            top_q = fmax(top_q, q.v[i]);
        for (float x : got)
            top_d = fmax(top_d, x);
        snprintf(what, sizeof(what), "spring %.1f, damping %.2f, mass %.1f keeps within 1.5%% of the recorded motion (worst %.2f%%)",
                 k.spring, k.damping, k.mass, worst / k.dist * 100);
        EXPECT2(worst < 0.015 * k.dist, what);
        snprintf(what, sizeof(what), "spring %.1f, damping %.2f, mass %.1f overshoots as the table does (%.2f%%, table %.2f%%)",
                 k.spring, k.damping, k.mass, (top_d - k.dist) / k.dist * 100, (top_q - k.dist) / k.dist * 100);
        EXPECT2(fabs(top_d - top_q) < 0.005 * k.dist, what);
    }

    // Retargeted mid-move, a spring keeps its velocity.
    {
        Target t;
        dil::SpringAnimation sp;
        sp.set_props(kOne, 1, &t);
        sp.to = 100; sp.has_to = true;
        sp.spring = 1.5f; sp.damping = 0.1f;
        sp.start();
        for (int i = 0; i < 10; ++i) sp.tick(0.016f, true);
        const float before = t.v[0];
        sp.tick(0.016f, true);
        const float step = t.v[0] - before;
        sp.to = 120;
        sp.restart();
        sp.tick(0.016f, true);
        EXPECT2(t.v[0] - (before + step) > step * 0.5f,
              "retargeted mid-move, the spring carries on at its speed rather than from rest");
    }

    // A spring with no spring and a velocity moves at that velocity.
    {
        Target t;
        dil::SpringAnimation sp;
        sp.set_props(kOne, 1, &t);
        sp.from = 0; sp.has_from = true; sp.to = 50; sp.has_to = true;
        sp.max_velocity = 100.0f;   // 100 a second: half a second
        sp.start();
        sp.tick(0.25f, true);
        near(t.v[0], 25, 1e-3, "velocity mode: 100 a second, a quarter second in");
        sp.tick(0.3f, true);
        EXPECT2(!sp.running() && t.v[0] == 50.0f, "velocity mode arrives");
    }

    // Modulus: 350 to 10 goes up through 360.
    {
        Target t;
        dil::SpringAnimation sp;
        sp.set_props(kOne, 1, &t);
        sp.from = 350; sp.has_from = true; sp.to = 10; sp.has_to = true;
        sp.spring = 2.0f; sp.damping = 0.3f; sp.modulus = 360.0f;
        sp.start();
        sp.tick(0.048f, true);
        EXPECT2(t.v[0] > 350.0f || t.v[0] < 10.0f, "modulus 360: 350 to 10 goes the short way, past 0");
        for (int i = 0; i < 600 && sp.running(); ++i) sp.tick(0.016f, true);
        EXPECT2(!sp.running() && t.v[0] == 10.0f, "and comes to rest on 10");
    }

    // SmoothedAnimation from 20 to 180: how long it takes, that it only moves
    // forward and lands on `to`, and that the frame rate does not change it.
    struct Case { SmoothSpec k; float secs; const char* what; };
    const Case kCases[] = {
        { { 200, -1, -1 },  0.8f,            "velocity 200" },
        { { 200, 300, -1 }, 0.3f,            "velocity 200, duration 300" },
        { { 150, -1, 200 }, 160.0f / 150.0f, "velocity 150, maximumEasingTime 200" },
        { { 400, -1, 0 },   0.4f,            "velocity 400, maximumEasingTime 0" },
    };
    for (const Case& k : kCases)
    {
        const std::vector<float> got  = smooth_trace(k.k, 0.016f, 400);
        const std::vector<float> fine = smooth_trace(k.k, 0.004f, 1600);
        const float took = got.size() * 0.016f;
        snprintf(what, sizeof(what), "SmoothedAnimation %s takes %.0f ms (took %.0f)", k.what, k.secs * 1000, took * 1000);
        EXPECT2(took >= k.secs - 1e-4f && took < k.secs + 0.016f + 1e-4f, what);
        bool forward = true;
        for (size_t i = 0; i < got.size(); ++i)
            forward = forward && got[i] <= 180.0f && got[i] >= (i ? got[i - 1] : 20.0f);
        snprintf(what, sizeof(what), "SmoothedAnimation %s only moves forward and lands on `to`", k.what);
        EXPECT2(forward && !got.empty() && got.back() == 180.0f, what);
        double worst = 0;
        for (size_t i = 0; i < got.size() && 4 * i + 3 < fine.size(); ++i)
            worst = fmax(worst, fabs(got[i] - fine[4 * i + 3]));
        snprintf(what, sizeof(what), "SmoothedAnimation %s at 4 ms and 16 ms frames agree (worst %.5f)", k.what, worst);
        EXPECT2(worst < 1e-2, what);
    }

    // Against the reference itself: SmoothedAnimation, recorded a millisecond at a time.
    for (size_t s = 0; s < sizeof(kRefSmooths) / sizeof(kRefSmooths[0]); ++s)
    {
        const RefSmoothCase&      k   = kRefSmooths[s];
        const RefTrace&           q   = kRefSmoothTraces[s];
        const std::vector<float> got = smooth_trace({ (float)k.velocity, (float)k.duration, (float)k.easing }, 0.001f, q.n + 50);
        // the driver picks a move up a little irregularly in its first few
        // milliseconds, so the recording is aligned by the shift that fits it
        // best and its first 5 ms are left out.
        double worst = 1e9;
        int    shift = 0;
        for (int sh = -4; sh <= 4; ++sh)
        {
            double w = 0;
            for (int i = 5; i < q.n; ++i)
            {
                const int j = i + sh;
                w = fmax(w, fabs((j < 0 ? 20.0f : j < (int)got.size() ? got[j] : 180.0f) - q.v[i]));
            }
            if (w < worst)
            {
                worst = w;
                shift = sh;
            }
        }
        snprintf(what, sizeof(what), "SmoothedAnimation velocity %g, duration %g, maximumEasingTime %g draws the recorded curve (worst %.4f, %+d ms)",
                 k.velocity, k.duration, k.easing, worst, shift);
        EXPECT2(worst < 0.05, what);
    }

    // The profiles' shapes.
    {
        // No easing limit: a triangle, from rest, half way at half time, at rest.
        const std::vector<float> tri = smooth_trace(kCases[0].k, 0.016f, 400);
        EXPECT2(tri[0] - 20.0f < 0.2f, "a smoothed move starts from rest");
        near(tri[24], 100.0, 1e-2, "a triangle profile is half way at half its time");
        EXPECT2(tri[tri.size() - 2] > 179.8f, "and arrives slowing to rest");
        // maximumEasingTime 200: 100 ms ramps around a cruise at a steady speed.
        const std::vector<float> trap = smooth_trace(kCases[2].k, 0.016f, 400);
        const double top = 160.0 / (160.0 / 150.0 - 0.1);
        double worst = 0;
        for (int i = 12; i < 55; ++i)
            worst = fmax(worst, fabs((trap[i] - trap[i - 1]) / 0.016 - top));
        snprintf(what, sizeof(what), "maximumEasingTime 200 cruises at %.1f between its ramps (worst %.4f)", top, worst);
        EXPECT2(worst < 0.1, what);
        // maximumEasingTime 0: no easing, a steady 400 a second.
        const std::vector<float> flat = smooth_trace(kCases[3].k, 0.016f, 400);
        worst = fabs(flat[0] - 20.0f - 6.4f);
        for (size_t i = 1; i + 1 < flat.size(); ++i)
            worst = fmax(worst, fabs(flat[i] - flat[i - 1] - 6.4f));
        snprintf(what, sizeof(what), "maximumEasingTime 0 moves at a steady 400 a second (worst %.5f)", worst);
        EXPECT2(worst < 1e-3, what);
    }

    // Smoothed, turned round mid-move: Eased slows through the turn, Immediate
    // turns at once from rest, Sync goes straight to the end.
    {
        const dil::SmoothedAnimation::Reversing kModes[] = {
            dil::SmoothedAnimation::Reversing::Eased,
            dil::SmoothedAnimation::Reversing::Immediate,
            dil::SmoothedAnimation::Reversing::Sync,
        };
        for (int m = 0; m < 3; ++m)
        {
            Target t;
            dil::SmoothedAnimation sm;
            sm.set_props(kOne, 1, &t);
            sm.from = 0; sm.has_from = true; sm.to = 200; sm.has_to = true;
            sm.velocity = 200;
            sm.reversing = kModes[m];
            sm.start();
            for (int i = 0; i < 20; ++i) sm.tick(0.016f, true);
            const float here = t.v[0];
            sm.to = 0;
            sm.restart();
            sm.tick(0.016f, true);
            if (m == 0)
                EXPECT2(t.v[0] > here, "Eased reversing: still moving forward a frame after turning round");
            else if (m == 1)
                EXPECT2(t.v[0] < here && here - t.v[0] < 1.0f, "Immediate reversing: heading back at once, from rest");
            else
                EXPECT2(t.v[0] == 0.0f && !sm.running(), "Sync reversing: straight to the end");
            for (int i = 0; i < 200 && sm.running(); ++i) sm.tick(0.016f, true);
            EXPECT2(t.v[0] == 0.0f, "and it gets back to 0");
        }
    }

    // A Behavior's tree: the first value jumps, a change moves through the
    // spring, and a curve can take over.
    {
        dil::AnimTreeReal follow;
        dil::SpringAnimation sp;
        static const dil::AnimProp kFollow[] = {
            { &dil::AnimTree::write_cb, &dil::AnimTree::read_cb, &dil::AnimTree::target_cb, 1 },
        };
        sp.set_props(kFollow, 1, &follow);
        sp.spring = 2.0f; sp.damping = 0.25f; sp.epsilon = 0.05f;
        follow.bind(&sp);

        follow.to(10.0f, dil::AnimSpec::follow());
        EXPECT2(follow.value() == 10.0f && !follow.running(), "a Behavior's first value is a jump");
        follow.to(110.0f, dil::AnimSpec::follow());
        EXPECT2(follow.value() == 10.0f && follow.running(), "a change starts the tree, from where the value is");
        follow.step(0.016f);
        EXPECT2(follow.value() > 10.0f && follow.value() < 110.0f, "the spring moves it");
        const std::vector<float> alone = spring_trace(10, 110, 2.0f, 0.25f, 0.016f, 1, 1, 0, 0.05f);
        near(follow.value(), alone[0], 1e-4, "through the tree, the spring moves as one on its own does");
        int n = 0;
        while (follow.running() && n++ < 500)
            follow.step(0.016f);
        EXPECT2(follow.value() == 110.0f, "the tree ends on the Behavior's target");

        follow.to(200.0f, dil::AnimSpec::follow());
        for (int i = 0; i < 5; ++i) follow.step(0.016f);
        const float mid = follow.value();
        dil::AnimSpec curve;
        curve.ms = 100.0f;
        follow.to(0.0f, curve);
        follow.step(0.05f);
        near(follow.value(), mid / 2, 1e-2, "a transition's curve takes over from where the tree left it");
        follow.step(0.06f);
        EXPECT2(follow.value() == 0.0f && !follow.running(), "and ends where it was sent");
    }

    // A width through a tree: offset and fraction both move.
    {
        dil::AnimTreeSize follow;
        dil::NumberAnimation na;
        static const dil::AnimProp kFollow[] = {
            { &dil::AnimTree::write_cb, &dil::AnimTree::read_cb, &dil::AnimTree::target_cb, 2 },
        };
        na.set_props(kFollow, 1, &follow);
        na.ms = 100;
        follow.bind(&na);
        follow.to(0.5f, 0.0f, dil::AnimSpec::follow());
        follow.to(1.0f, -40.0f, dil::AnimSpec::follow());
        follow.step(0.05f);
        near(follow.frac(), 0.75, 1e-3, "a width's fraction moves half way");
        near(follow.off(), -20, 1e-3, "and its offset with it");
    }

    // animate's delay, iteration-count and direction.
    {
        dil::AnimReal a;
        a.set(0.0f);
        dil::AnimSpec s;
        s.ms = 100.0f;
        s.delay = 50.0f;
        a.to(10.0f, s);
        a.step(0.04f);
        EXPECT2(a.value() == 0.0f, "nothing moves during the delay");
        a.step(0.06f);
        near(a.value(), 5.0f, 1e-3, "100 ms in, after a 50 ms delay: half way");

        dil::AnimReal b;
        b.set(0.0f);
        dil::AnimSpec alt;
        alt.ms = 100.0f;
        alt.iterations = 2;
        alt.direction = 2;   // alternate
        b.to(10.0f, alt);
        b.step(0.15f);
        near(b.value(), 5.0f, 1e-3, "alternate, 150 ms: half way back");
        b.step(0.06f);
        EXPECT2(!b.running() && b.value() == 0.0f, "alternate twice ends where it started");

        dil::AnimReal c;
        c.set(0.0f);
        dil::AnimSpec rev;
        rev.ms = 100.0f;
        rev.direction = 1;   // reverse
        c.to(10.0f, rev);
        c.step(0.025f);
        near(c.value(), 7.5f, 1e-3, "reverse: runs from the end");

        dil::AnimReal d;
        d.set(0.0f);
        dil::AnimSpec forever;
        forever.ms = 100.0f;
        forever.iterations = -1;
        d.to(10.0f, forever);
        for (int i = 0; i < 100; ++i) d.step(0.037f);
        EXPECT2(d.running(), "iteration-count -1 never ends");

        dil::AnimReal e;
        e.set(0.0f);
        dil::AnimSpec eased;
        eased.ms = 100.0f;
        eased.easing = dil::EasingCurve(dil::Easing::OutBounce);
        e.to(10.0f, eased);
        e.step(0.05f);
        near(e.value(), 10 * ref_at("OutBounce", 0.5), 1e-3, "animate along a named curve");
    }
}

DIL_TEST(AnimElements, transitions_hold_reverse_release)
{
    // Two followers held by one transition: a sequence moves the first, then
    // the second, each from where it was to where the state sent it.
    dil::AnimTreeReal wide, tall;
    wide.set(10.0f);
    tall.set(20.0f);

    dil::Transition          tr;
    dil::SequentialAnimation seq;
    dil::NumberAnimation     first, second;
    static const dil::AnimProp kWide[] = {
        { &dil::AnimTree::held_write_cb, &dil::AnimTree::read_cb, &dil::AnimTree::target_cb, 1 },
    };
    first.set_props(kWide, 1, &wide);
    first.ms = 100;
    static const dil::AnimProp kTall[] = {
        { &dil::AnimTree::held_write_cb, &dil::AnimTree::read_cb, &dil::AnimTree::target_cb, 1 },
    };
    second.set_props(kTall, 1, &tall);
    second.ms = 100;
    second.easing = dil::EasingCurve(dil::Easing::InQuad);
    seq.add(&first);
    seq.add(&second);
    tr.add(&seq);

    wide.to(110.0f, dil::AnimSpec::hold(&tr));
    tall.to(220.0f, dil::AnimSpec::hold(&tr));
    EXPECT2(wide.value() == 10.0f && tall.value() == 20.0f, "held: the state's value is only aimed at");
    tr.run(false);
    tr.tick(0.05f, true);
    EXPECT2(wide.step(0.05f) && !tall.step(0.05f), "the sequence moves the first, not yet the second");
    near(wide.value(), 60, 1e-3, "the first half way");
    near(tall.value(), 20, 1e-3, "the second where it was");
    tr.tick(0.1f, true);
    wide.step(0.1f);
    tall.step(0.1f);
    near(wide.value(), 110, 1e-3, "the first arrived");
    near(tall.value(), 20 + 200 * ref_at("InQuad", 0.5), 1e-2, "the second half way, along its own curve");
    tr.tick(0.06f, true);
    tall.step(0.06f);
    EXPECT2(!tr.running() && tall.value() == 220.0f, "the transition ends with both where the state sent them");

    // Reversed: the second first, and each along 1 - e(1 - t).
    wide.to(10.0f, dil::AnimSpec::hold(&tr));
    tall.to(20.0f, dil::AnimSpec::hold(&tr));
    tr.run(true);
    tr.tick(0.05f, true);
    EXPECT2(tall.step(0.05f) && !wide.step(0.05f), "reversed, the sequence starts with its last child");
    near(tall.value(), 220 + (20 - 220) * (1 - ref_at("InQuad", 0.5)), 1e-2, "reversed curve half way");
    tr.tick(0.2f, true);
    wide.step(0.2f);
    tall.step(0.2f);
    EXPECT2(!tr.running() && wide.value() == 10.0f && tall.value() == 20.0f,
            "reversed, both end where the state sent them");

    // A change that is not a state change releases a held value: the
    // transition's animation, still running, no longer moves it.
    wide.to(110.0f, dil::AnimSpec::hold(&tr));
    tr.run(false);
    tr.tick(0.05f, true);
    wide.step(0.05f);
    near(wide.value(), 60, 1e-3, "held and half way");
    wide.to(0.0f, dil::AnimSpec{});
    EXPECT2(wide.value() == 0.0f, "a jump releases it");
    tr.tick(0.02f, true);
    EXPECT2(!wide.step(0.02f) && wide.value() == 0.0f, "the running transition leaves it alone");
    tr.stop();
    tr.tick(0.0f, true);

    // Aimed again where it is already going, it stays held.
    wide.to(50.0f, dil::AnimSpec::hold(&tr));
    tr.run(false);
    tr.tick(0.05f, true);
    wide.step(0.05f);
    wide.to(50.0f, dil::AnimSpec{});
    tr.tick(0.02f, true);
    EXPECT2(wide.step(0.02f), "the same target again keeps the transition moving it");

    // Its transition stopped short, and aimed again at the same target by a
    // change of its own: it goes there.
    wide.to(90.0f, dil::AnimSpec::hold(&tr));
    tr.run(false);
    tr.tick(0.05f, true);
    wide.step(0.05f);
    tr.stop();
    wide.to(90.0f, dil::AnimSpec{});
    EXPECT2(wide.step(0.0f) && wide.value() == 90.0f, "a stopped transition's value goes where it was sent");
    tr.tick(0.0f, true);

    // Which transition a change picks: how closely from and to describe it.
    EXPECT2(dil::transition_fit(1, { 1 }, false, 2, { 2, 3 }, false) == 2 &&
                dil::transition_fit(1, {}, true, 2, { 2 }, false) == 1 &&
                dil::transition_fit(1, {}, true, 2, {}, true) == 0 &&
                dil::transition_fit(1, { 3 }, false, 2, {}, true) == -1,
            "transition_fit counts the sides that name their state, -1 when one does not match");

    // A PropertyAction's jump.
    dil::AnimTreeReal flag;
    flag.set(0.0f);
    flag.to(1.0f, dil::AnimSpec::hold(&tr));
    dil::AnimTree::held_jump_cb(&flag);
    EXPECT2(flag.step(0.0f) && flag.value() == 1.0f, "a PropertyAction jumps a held value to its target");
}

// ---- frame scheduling (v8 stage 5) ------------------------------------------------

namespace {

// What the animations asked for since the last take, and the clock
// want_frame_in() counts from.
dil::FrameWants g_wants;
double          g_clock = 0.0;

} // namespace

namespace dil {

void want_next_frame() { g_wants.next = true; }
void want_frame_at(double time)
{
    if (time < g_wants.at)
        g_wants.at = time;
}
void want_frame_in(double seconds) { want_frame_at(g_clock + seconds); }
// No frame clock (serial 0): an animation's delay counts the dt it is
// stepped by, as these tests step it (Anim::step, 2026-10-24).
uint64_t frame_serial() { return 0; }
double   frame_time() { return g_clock; }
FrameWants take_frame_wants()
{
    const FrameWants w = g_wants;
    g_wants = FrameWants{};
    return w;
}

// Fast frames (dil.cpp's, 2026-10-20): nothing here is drawn, so an
// animation dilc would mark fast is an ordinary one.
void want_fast_frame() { g_wants.next = true; }
void fast_register(Animation*, const FastAnimOps*) {}
void fast_unregister(Animation*) {}
bool in_fast_frame() { return false; }

} // namespace dil

DIL_TEST(AnimElements, what_animations_ask_for_each_frame)
{
    Target t;
    const dil::AnimProp props[] = { { write1, read1 } };

    // A started animation asks for the frame it begins in, and every frame it
    // runs in asks for the next; the one it ends in does not.
    dil::NumberAnimation a;
    a.ms     = 100.0f;
    a.to     = 1.0f;
    a.has_to = true;
    a.set_props(props, 1, &t);
    g_wants = dil::FrameWants{};
    EXPECT2(g_wants.idle(), "nothing asked before anything starts");
    a.start();
    EXPECT2(g_wants.next, "start() asks for the next frame");
    g_wants = dil::FrameWants{};
    a.tick(0.05f, true);
    EXPECT2(g_wants.next, "running, it asks for the next frame");
    g_wants = dil::FrameWants{};
    a.tick(0.06f, true);
    EXPECT2(!a.running() && g_wants.idle(), "the frame it ends in asks for nothing");

    // Paused, it asks for nothing; resumed, it asks again.
    a.start();
    a.tick(0.01f, true);
    a.pause();
    g_wants = dil::FrameWants{};
    a.tick(0.01f, true);
    EXPECT2(g_wants.idle(), "paused, it asks for nothing");
    a.resume();
    EXPECT2(g_wants.next, "resume() asks for the next frame");
    a.stop();

    // Not settled yet, it waits without asking again: start() already asked.
    g_wants = dil::FrameWants{};
    a.start();
    g_wants = dil::FrameWants{};
    a.tick(0.01f, false);
    EXPECT2(g_wants.idle(), "waiting for the component to settle asks for nothing more");
    a.stop();

    // A follower asks while it moves, and during a delay asks for its end.
    dil::AnimReal f;
    f.set(0.0f);
    g_wants = dil::FrameWants{};
    f.to(1.0f, dil::AnimSpec{ 100.0f });
    EXPECT2(g_wants.next, "a follower told to move asks for the next frame");
    g_wants = dil::FrameWants{};
    f.step(0.05f);
    EXPECT2(g_wants.next, "a follower on its way asks for the next frame");
    g_wants = dil::FrameWants{};
    f.step(0.06f);
    EXPECT2(g_wants.idle(), "a follower that arrived asks for nothing");

    dil::AnimSpec later{ 100.0f };
    later.delay = 300.0f;
    f.to(0.0f, later);
    g_wants = dil::FrameWants{};
    g_clock = 10.0;
    f.step(0.1f);
    near(g_wants.at, 10.2, 1e-6, "waiting out a delay, a follower asks for the moment it ends");
    EXPECT2(!g_wants.next, "...and not for the next frame");
}
