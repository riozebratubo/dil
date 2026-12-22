// Background-input probe (2026-11-17). See bg-input-probe.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir bg-input-1117 -Dil bg-input-probe.dil -Cpp bg_input_1117_dtest.cpp
#include "bg-input-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"

#include <string>

using dil::test::Screen;
using Probe = ui::BgInputProbe;
namespace keys = dil::keys;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 800.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;   // px == dp
    o.dt     = 1.0f / 60.0f;
    return o;
}

std::string num(double v) { return std::to_string(v); }

} // namespace

// ---- A: StackLayout --------------------------------------------------------------

DIL_TEST(BgInput, stacklayout_keys)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    s.call(&Probe::fn_focusSlA);
    s.key(keys::Key_Right);
    const double before = s->slAValue();
    EXPECT2(before == 6.0, "control check: Right on the shown, focused slider steps it (" + num(before) + ")");
    s.call(&Probe::fn_showA1);
    s.settle();
    s.key(keys::Key_Right);
    s.key(keys::Key_Right);
    EXPECT2(s->slAValue() == before, "A keys: slider on hidden StackLayout page went " + num(before) + " -> " +
                                         num(s->slAValue()));
}

DIL_TEST(BgInput, stacklayout_wheel)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#slA").rect();
    s.call(&Probe::fn_showA1);
    s.settle();
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, 1.0f);
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, 1.0f);
    EXPECT2(s->slAValue() == 5.0, "A wheel: hidden page's slider is " + num(s->slAValue()));
}

DIL_TEST(BgInput, stacklayout_held_pointer)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#slA").rect();
    const float y = r.y + r.h * 0.5f, x = r.x + r.w * 0.5f;
    s.press(0, x, y, dil::PointerDevice::Mouse);
    const double at_press = s->slAValue();
    s.call(&Probe::fn_showA1);   // the page goes while the button is held
    s.move(0, x + 60.0f, y, dil::PointerDevice::Mouse);
    s.move(0, x + 90.0f, y, dil::PointerDevice::Mouse);
    s.release(0, x + 90.0f, y, dil::PointerDevice::Mouse);
    s.settle();
    EXPECT2(s->slAValue() == at_press, "A grab: slider dragged after its page was hidden went " + num(at_press) +
                                           " -> " + num(s->slAValue()));
}

DIL_TEST(BgInput, stacklayout_shortcut)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    s.key('K', keys::ControlModifier);
    EXPECT2(s->aShortcut() == 1, "control check: Ctrl+K on the shown page fires (" + num(s->aShortcut()) + ")");
    s.call(&Probe::fn_showA1);
    s.settle();
    s.key('K', keys::ControlModifier);
    EXPECT2(s->aShortcut() == 1, "A shortcut: a Shortcut on the hidden StackLayout page fired; count " +
                                     num(s->aShortcut()));
}

// ---- B: StackView ----------------------------------------------------------------

DIL_TEST(BgInput, stackview_keys_and_wheel)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#slB").rect();
    s.call(&Probe::fn_focusSlB);
    s.call(&Probe::fn_pushBB);
    s.settle();
    s.key(keys::Key_Right);
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, 1.0f);
    EXPECT2(s->slBValue() == 5.0, "B settled: slider under the top page is " + num(s->slBValue()));
    // The wheel above landed on the top page's slider, which sits at the same spot.
    const double start = s->slBBValue();
    s.call(&Probe::fn_focusSlBB);
    s.key(keys::Key_Right);
    const double after_key = s->slBBValue();
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, 1.0f);
    EXPECT2(after_key == start + 1.0, "control check: the top page's slider takes a key: " + num(start) + " -> " +
                                          num(after_key));
    EXPECT2(s->slBBValue() > after_key, "control check: the top page's slider takes the wheel: " +
                                            num(s->slBBValue()));
}

DIL_TEST(BgInput, stackview_during_push)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#slB").rect();
    s.call(&Probe::fn_focusSlB);
    s.call(&Probe::fn_pushBB);   // call() runs some frames; the 300 ms slide is still going
    s.wheel(r.x + 20.0f, r.y + r.h * 0.5f, 0.0f, 1.0f);
    const double after_wheel = s->slBValue();
    s.key(keys::Key_Right);
    const double after_key = s->slBValue();
    s.settle();
    EXPECT2(after_wheel == 5.0, "B busy wheel: slider on the page being covered went 5 -> " + num(after_wheel));
    EXPECT2(after_key == after_wheel, "B busy key: slider on the page being covered went " + num(after_wheel) +
                                          " -> " + num(after_key));
}

// ---- C: SwipeView ----------------------------------------------------------------

DIL_TEST(BgInput, swipeview_keys_after_page_change)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    s.call(&Probe::fn_focusSlC);
    s.call(&Probe::fn_swipeC1);
    s.settle();
    EXPECT2(s->cIndex() == 1, "on page 2");
    printf("C: slider on page 1 still has active focus: %s\n", s->slCFocus() ? "yes" : "no");
    s.key(keys::Key_Right);
    s.key(keys::Key_Right);
    EXPECT2(s->slCValue() == 5.0, "C keys: slider on the SwipeView page scrolled away went 5 -> " +
                                      num(s->slCValue()));
}

DIL_TEST(BgInput, swipeview_tab_reaches_offscreen_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    s.call(&Probe::fn_swipeC1);
    s.settle();
    s.call(&Probe::fn_park);
    bool reached = false, reached_current = false;
    for (int i = 0; i < 16; ++i)
    {
        s.key(keys::Key_Tab);
        reached = reached || s->slCFocus();
        if (s->slC1Focus() && !reached_current)
        {
            reached_current = true;
            s.key(keys::Key_Right);
            EXPECT2(s->slC1Value() == 6.0, "control check: Right on the shown page's slider stepped it to " +
                                               num(s->slC1Value()));
        }
    }
    EXPECT2(reached_current, "control check: Tab reaches the slider on the SwipeView page shown");
    if (reached)
    {
        s.key(keys::Key_Right);
        printf("C tab: Tab reached the offscreen slider; Right then made it %s\n", num(s->slCValue()).c_str());
    }
    EXPECT2(!reached, "C tab: Tab moved focus onto a slider on a SwipeView page that is not shown");
}

DIL_TEST(BgInput, swipeview_wheel_offscreen)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    // Page 2's slider lies logically at x 310..510, outside the clipped view.
    s.wheel(400.0f, 240.0f + 10.0f + 10.0f, 0.0f, 1.0f);
    EXPECT2(s->slC1Value() == 5.0, "C wheel: offscreen page's slider is " + num(s->slC1Value()));
}

// ---- D: visible: false -----------------------------------------------------------

DIL_TEST(BgInput, hidden_parent_keys_and_wheel)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#slD").rect();
    s.call(&Probe::fn_focusSlD);
    s.call(&Probe::fn_hideD);
    s.settle();
    s.key(keys::Key_Right);
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, 1.0f);
    EXPECT2(s->slDValue() == 5.0, "D: slider whose parent is hidden is " + num(s->slDValue()));
}

// ---- F: open ComboBox list -------------------------------------------------------

DIL_TEST(BgInput, combo_list_open_when_page_goes)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    s.tap("#cbF");
    s.settle();
    EXPECT2(s->cbFOpen(), "control check: the list opened");
    s.call(&Probe::fn_showF1);
    s.settle();
    printf("F: list still open after its page was hidden: %s\n", s->cbFOpen() ? "yes" : "no");
    s.key(keys::Key_Down);
    s.key(keys::Key_Return);
    s.settle();
    EXPECT2(s->cbFIndex() == 0, "F keys: ComboBox on the hidden page picked index " + num(s->cbFIndex()));
}

DIL_TEST(BgInput, combo_list_open_when_page_goes_click)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    const dil::Rect r = s.find("#cbF").rect();
    s.tap("#cbF");
    s.settle();
    EXPECT2(s->cbFOpen(), "control check: the list opened");
    s.call(&Probe::fn_showF1);
    s.settle();
    // Rows run down from the box (or over it); try a few points under it.
    for (float dy = 20.0f; dy <= 160.0f && s->cbFIndex() == 0; dy += 20.0f)
    {
        if (!s->cbFOpen())
            break;
        s.tap(r.x + r.w * 0.5f, r.y + r.h + dy);
        s.settle();
    }
    EXPECT2(s->cbFIndex() == 0, "F click: ComboBox on the hidden page picked index " + num(s->cbFIndex()));
}

// ---- E: Keys.forwardTo -----------------------------------------------------------

DIL_TEST(BgInput, forward_to_hidden_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    s.call(&Probe::fn_focusFwdE);
    s.key(keys::Key_Right);
    s.key(keys::Key_Right);
    EXPECT2(s->slEValue() == 5.0, "E forwardTo: slider on a hidden StackLayout page went 5 -> " +
                                      num(s->slEValue()));
}
