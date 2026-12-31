// Prints what each control of behaviour-probe.dil does with a key, a mouse
// press or the wheel. It asserts nothing: it is for reading, one control
// beside the one it should agree with.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil behaviour-probe.dil -Cpp behaviour_probe_dtest.cpp
#include "behaviour-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>

using dil::test::Screen;
using P = ui::BehaviourProbe;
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
void click(S& s, float x, float y)
{
    s.hover(x, y);
    s.press(1, x, y, dil::PointerDevice::Mouse);
    s.release(1, x, y, dil::PointerDevice::Mouse);
    s.frames(3);
}
} // namespace

DIL_TEST(Behaviour, return_on_a_row)
{
    S s(opts());
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusItem(c); });
    s.key(K::Key_Return);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusSwipe(c); });
    s.key(K::Key_Return);
    printf("PROBE return: ItemDelegate clicks=%d SwipeDelegate clicks=%d\n", (int)s->itemClicks(), (int)s->swipeClicks());
    s.key(K::Key_Space);
    printf("PROBE space:  SwipeDelegate clicks=%d\n", (int)s->swipeClicks());
}

DIL_TEST(Behaviour, plus_on_the_minute_box)
{
    S s(opts());
    s.frames(3);
    // Tab from the dial's hour box to the minute box, mode still "hour".
    dil::Rect r = s.find("#tp").rect();
    click(s, r.x + r.w * 0.5f - 60.0f, r.y + 40.0f);
    s.key(K::Key_Tab);
    s.key(K::Key_Up);
    printf("PROBE minute box, Up:   %d:%d (from 9:20)\n", (int)s->hour(), (int)s->minute());
    s.key(K::Key_Plus);
    printf("PROBE minute box, Plus: %d:%d\n", (int)s->hour(), (int)s->minute());
}

DIL_TEST(Behaviour, steps_from_off_the_grid)
{
    S s(opts());
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusSlider(c); });
    s.key(K::Key_Right);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusRange(c); });
    s.key(K::Key_Right);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusPage(c); });
    s.key(K::Key_PageUp);
    printf("PROBE step 0.1 from 0.25: Slider Right=%.17g RangeSlider Right=%.17g..%.17g Slider PageUp=%.17g\n",
           (double)s->sliderValue(), (double)s->rangeFirst(), (double)s->rangeSecond(), (double)s->pageValue());
}

DIL_TEST(Behaviour, a_wrapping_dial)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#dl").rect();
    s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, 1.0f);
    s.frames(3);
    printf("PROBE dial at 10 of 0..10, wrap: wheel up=%g\n", (double)s->dialValue());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusDial(c); });
    s.key(K::Key_Up);
    printf("PROBE dial then Up key=%g\n", (double)s->dialValue());
}

DIL_TEST(Behaviour, a_mouse_on_a_spin_boxs_number)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#plainSpin").rect();
    click(s, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    printf("PROBE plain SpinBox clicked: ring=%d focus=%d keyboardNavigation=%d\n",
           (int)s->plainRing(), (int)s->plainFocus(), (int)s->keysInUse());
    r = s.find("#editSpin").rect();
    click(s, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    printf("PROBE editable SpinBox clicked: ring=%d\n", (int)s->editRing());
}

DIL_TEST(Behaviour, paddings)
{
    S s(opts());
    s.frames(40);
    // The whole page, to look at: DIL_PROBE_SHOT names the file, and the run
    // takes -update-goldens.
    if (const char* shot = getenv("DIL_PROBE_SHOT"))
        s.grab().matches(shot);
    printf("PROBE TextArea top=%g bottom=%g; contained LoadingIndicator %gx%g\n", (double)s->areaTop(),
           (double)s->areaBottom(), (double)s->loadW(), (double)s->loadH());
}
