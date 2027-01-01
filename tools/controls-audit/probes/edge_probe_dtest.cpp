// Prints what the controls of edge-probe.dil are left holding after values a
// screen should not have written. It asserts nothing: it is for reading.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil edge-probe.dil -Cpp edge_probe_dtest.cpp [-Style fluent]
#include "edge-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>

using dil::test::Screen;
using P = ui::EdgeProbe;
using S = Screen<P>;
namespace K = dil::keys;

namespace {
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}
void focus(S& s, int n)
{
    s.call_with([n](P& p, const dil::Ctx& c) { p.fn_focusOn(c, n); });
    s.frames(2);
}
void click(S& s, const char* sel)
{
    const dil::Rect r = s.find(sel).rect();
    const float     x = r.x + 14.0f, y = r.y + r.h * 0.5f;
    s.hover(x, y);
    s.press(1, x, y, dil::PointerDevice::Mouse);
    s.release(1, x, y, dil::PointerDevice::Mouse);
    s.frames(3);
}
} // namespace

DIL_TEST(Edge, as_written)
{
    S s(opts());
    s.frames(5);
    printf("EDGE start: combo %d '%s' shown '%s'; tumbler %d '%s'; tabs %d of %d; seg %d; pages %d\n",
           (int)s->comboIndex(), s->comboText().c_str(), s->comboShown().c_str(), (int)s->tumblerIndex(),
           s->tumblerText().c_str(), (int)s->tabIndex(), (int)s->tabCount(), (int)s->segIndex(), (int)s->pageIndex());
    printf("EDGE start: spin %d '%s'; backwards spin (20..10, 15) %d; bar 25 of 0..10 pos %g; bar 5..5 pos %g\n",
           (int)s->spinValue(), s->spinShown().c_str(), (int)s->backSpinValue(), (double)s->barPos(),
           (double)s->flatBarPos());
    printf("EDGE start: slider 10..0 value %g pos %g; slider 3..3 value %g; swipe %d of %d\n", (double)s->backValue(),
           (double)s->backPos(), (double)s->flatValue(), (int)s->swIndex(), (int)s->swCount());
    printf("EDGE start: segments in a 150 dp column are %g wide; four names left to themselves %g\n",
           (double)s->narrowSegW(), (double)s->wideSegW());
}

DIL_TEST(Edge, indexes_past_the_end)
{
    S s(opts());
    s.frames(5);
    s.call_with([](P& p, const dil::Ctx& c) {
        p.fn_comboTo(c, 9);
        p.fn_tumblerTo(c, 9);
        p.fn_tabTo(c, 9);
        p.fn_segTo(c, 9);
        p.fn_pageTo(c, 9);
        p.fn_spinTo(c, 99);
        p.fn_swTo(c, 9);
    });
    s.frames(20);
    printf("EDGE written 9: combo %d '%s'; tumbler %d '%s'; tabs %d; seg %d; pages %d; spin(99 of 10..20) %d; swipe %d\n",
           (int)s->comboIndex(), s->comboText().c_str(), (int)s->tumblerIndex(), s->tumblerText().c_str(),
           (int)s->tabIndex(), (int)s->segIndex(), (int)s->pageIndex(), (int)s->spinValue(), (int)s->swIndex());
    s.call_with([](P& p, const dil::Ctx& c) {
        p.fn_comboTo(c, -5);
        p.fn_tumblerTo(c, -5);
        p.fn_tabTo(c, -5);
        p.fn_segTo(c, -5);
        p.fn_pageTo(c, -5);
        p.fn_spinTo(c, -5);
        p.fn_swTo(c, -5);
    });
    s.frames(20);
    printf("EDGE written -5: combo %d '%s'; tumbler %d '%s'; tabs %d; seg %d; pages %d; spin %d; swipe %d\n",
           (int)s->comboIndex(), s->comboText().c_str(), (int)s->tumblerIndex(), s->tumblerText().c_str(),
           (int)s->tabIndex(), (int)s->segIndex(), (int)s->pageIndex(), (int)s->spinValue(), (int)s->swIndex());
}

DIL_TEST(Edge, a_model_that_shrinks)
{
    S s(opts());
    s.frames(5);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_shrink(c); });
    s.frames(20);
    printf("EDGE model of 4 -> 1: combo %d '%s' shown '%s'; tumbler %d '%s'; seg %d; pages %d\n", (int)s->comboIndex(),
           s->comboText().c_str(), s->comboShown().c_str(), (int)s->tumblerIndex(), s->tumblerText().c_str(),
           (int)s->segIndex(), (int)s->pageIndex());
    focus(s, 0);
    s.key(K::Key_Down);
    focus(s, 1);
    s.key(K::Key_Down);
    focus(s, 12);
    s.key(K::Key_Right);
    s.frames(10);
    printf("EDGE ...then a key: combo %d; tumbler %d; pages %d\n", (int)s->comboIndex(), (int)s->tumblerIndex(),
           (int)s->pageIndex());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_empty(c); });
    s.frames(20);
    printf("EDGE model -> none: combo %d '%s'; tumbler %d '%s'; seg %d; pages %d\n", (int)s->comboIndex(),
           s->comboText().c_str(), (int)s->tumblerIndex(), s->tumblerText().c_str(), (int)s->segIndex(),
           (int)s->pageIndex());
    focus(s, 0);
    s.key(K::Key_Down);
    focus(s, 1);
    s.key(K::Key_Down);
    s.frames(10);
    printf("EDGE ...then a key: combo %d; tumbler %d\n", (int)s->comboIndex(), (int)s->tumblerIndex());
}

DIL_TEST(Edge, keys)
{
    S s(opts());
    s.frames(5);
    // Tabs: One, Two (current), Three (disabled), Four.
    focus(s, 2);
    s.key(K::Key_Right);
    printf("EDGE tabs, Right from Two over a disabled Three: %d\n", (int)s->tabIndex());
    s.key(K::Key_Right);
    printf("EDGE tabs, Right again at the last: %d\n", (int)s->tabIndex());
    s.key(K::Key_Home);
    printf("EDGE tabs, Home: %d\n", (int)s->tabIndex());

    focus(s, 4);
    s.key(K::Key_Right);
    printf("EDGE slider 10..0 at 2, Right: %g (pos %g)\n", (double)s->backValue(), (double)s->backPos());
    s.key(K::Key_Home);
    printf("EDGE slider 10..0, Home: %g\n", (double)s->backValue());
    focus(s, 5);
    s.key(K::Key_Right);
    printf("EDGE slider 3..3, Right: %g\n", (double)s->flatValue());

    focus(s, 10);
    s.key(K::Key_Up);
    printf("EDGE spin 20..10 at %d, Up: ", 15);
    printf("%d\n", (int)s->backSpinValue());
    focus(s, 11);
    s.key(K::Key_Up);
    printf("EDGE spin 0..10 step 7 wrap, Up from 0: %d", (int)s->bigStepValue());
    s.key(K::Key_Up);
    printf(", again: %d", (int)s->bigStepValue());
    s.key(K::Key_Up);
    printf(", again: %d\n", (int)s->bigStepValue());

    s.call_with([](P& p, const dil::Ctx& c) { p.fn_cross(c); });
    s.frames(5);
    printf("EDGE range 0.25..0.5, first written 0.9: %g..%g\n", (double)s->rangeFirst(), (double)s->rangeSecond());
}

DIL_TEST(Edge, activation_keys)
{
    S s(opts());
    s.frames(5);
    focus(s, 7);
    s.key(K::Key_Space);
    printf("EDGE tristate box, Space: state %d checked %d", (int)s->triState(), (int)s->triChecked());
    s.key(K::Key_Space);
    printf("; again: %d %d", (int)s->triState(), (int)s->triChecked());
    s.key(K::Key_Space);
    printf("; again: %d %d\n", (int)s->triState(), (int)s->triChecked());
    s.key(K::Key_Return);
    printf("EDGE tristate box, Return: state %d\n", (int)s->triState());

    focus(s, 8);
    s.key(K::Key_Space);
    printf("EDGE checked radio A, Space: A %d B %d", (int)s->radioA(), (int)s->radioB());
    s.key(K::Key_Right);
    printf("; Right: A %d B %d", (int)s->radioA(), (int)s->radioB());
    s.key(K::Key_Down);
    printf("; Down: A %d B %d\n", (int)s->radioA(), (int)s->radioB());

    focus(s, 9);
    s.key(K::Key_Space);
    printf("EDGE button, Space: %d clicks", (int)s->buttonClicks());
    s.key(K::Key_Return);
    printf("; Return: %d", (int)s->buttonClicks());
    s.key(K::Key_Enter);
    printf("; Enter: %d\n", (int)s->buttonClicks());

    // An editable spin box: typed past its range, then Return.
    focus(s, 3);
    click(s, "#spin");
    s.key(K::Key_A, K::ControlModifier);
    s.type("77");
    s.key(K::Key_Return);
    s.frames(5);
    printf("EDGE editable spin 10..20, typed 77 + Return: %d '%s'\n", (int)s->spinValue(), s->spinShown().c_str());
}
