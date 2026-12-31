// Fix1231b: the behaviour the second controls audit of 2026-12-31 fixed --
// Return on a SwipeDelegate, + and - on a TimePicker's boxes, steps taken from
// off the grid, the wheel on a wrapping Dial, a clicked SpinBox's ring, a
// TextArea's padding and a ComboBox's floating label.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1231b -Dil fix-probe.dil -Cpp fix_probe_dtest.cpp
#include "fix-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cmath>

using dil::test::Screen;
using P = ui::Fix1231bProbe;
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

DIL_TEST(Fix1231b, return_on_a_row)
{
    S s(opts());
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusItem(c); });
    s.key(K::Key_Return);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusSwipe(c); });
    s.key(K::Key_Return);
    DIL_COMPARE((int)s->itemClicks(), 1);
    DIL_COMPARE((int)s->swipeClicks(), 1);
    s.key(K::Key_Space);
    DIL_COMPARE((int)s->swipeClicks(), 2);
}

DIL_TEST(Fix1231b, plus_on_the_minute_box)
{
    S s(opts());
    s.frames(3);
    // Tab from the dial's hour box to the minute box, mode still "hour".
    dil::Rect r = s.find("#tp").rect();
    click(s, r.x + r.w * 0.5f - 60.0f, r.y + 40.0f);
    s.key(K::Key_Tab);
    s.key(K::Key_Up);
    DIL_COMPARE((int)s->minute(), 21);
    s.key(K::Key_Plus);
    DIL_COMPARE((int)s->hour(), 9);
    DIL_COMPARE((int)s->minute(), 22);
}

DIL_TEST(Fix1231b, steps_from_off_the_grid)
{
    S s(opts());
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusSlider(c); });
    s.key(K::Key_Right);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusRange(c); });
    s.key(K::Key_Right);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusPage(c); });
    s.key(K::Key_PageUp);
    DIL_VERIFY(std::fabs((double)s->sliderValue() - 0.3) < 1e-6);
    DIL_VERIFY(std::fabs((double)s->rangeFirst() - 0.3) < 1e-6);
    DIL_VERIFY(std::fabs((double)s->rangeSecond() - 0.75) < 1e-6);
    // On a step: a page from 0.25 is not 0.45.
    const double tenths = (double)s->pageValue() * 10.0;
    DIL_VERIFY(std::fabs(tenths - std::round(tenths)) < 1e-6);
}

DIL_TEST(Fix1231b, a_wrapping_dial)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#dl").rect();
    s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, 1.0f);
    s.frames(3);
    DIL_COMPARE((double)s->dialValue(), 0.0);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusDial(c); });
    s.key(K::Key_Up);
    DIL_COMPARE((double)s->dialValue(), 1.0);
}

DIL_TEST(Fix1231b, a_mouse_on_a_spin_boxs_number)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#plainSpin").rect();
    click(s, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    DIL_VERIFY(!s->plainRing());
    DIL_VERIFY(s->plainFocus());
    r = s.find("#editSpin").rect();
    click(s, r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    DIL_VERIFY(s->editRing());
}

DIL_TEST(Fix1231b, sizes_and_labels)
{
    S s(opts());
    s.frames(3);
    DIL_COMPARE((double)s->areaTop(), (double)s->areaBottom());
    // A label up over a pick, down in a box with none.
    DIL_VERIFY(s->pickedFloats());
    DIL_VERIFY(!s->unpickedFloats());
}
