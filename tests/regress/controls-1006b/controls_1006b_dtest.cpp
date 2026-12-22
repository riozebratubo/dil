// Controls review PASS 5 (2026-10-06): each check states the expected behaviour, so a
// FAIL is a finding confirmed. See controls-1006b-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1006b -Dil controls-1006b-probe.dil -Cpp controls_1006b_dtest.cpp
#include "controls-1006b-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1006b;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

float cx(const dil::Rect& r) { return r.x + r.w * 0.5f; }
float cy(const dil::Rect& r) { return r.y + r.h * 0.5f; }

std::string rs(const dil::Rect& r)
{
    return "(" + std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
           std::to_string(r.h) + ")";
}

// The bar's underline: a thin, visible child of the bar.
bool underline_of(dil::Item* bar, dil::Rect& out)
{
    if (!bar)
        return false;
    if (const std::vector<dil::Item*>* kids = bar->child_list())
        for (const dil::Item* k : *kids)
            if (k && k->visible && k->frame.h > 0.0f && k->frame.h <= 4.0f && k->frame.w > 0.0f)
            {
                out = k->frame;
                return true;
            }
    return false;
}

} // namespace

// TabBar lays out its visible tabs; the Material highlight follows the
// current one. A hidden tab must not shift or shrink the underline.
DIL_TEST(ControlsPass5, tab_bar_hidden_tab_underline)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect t2 = s.find("#h2").rect();
    dil::Rect under{};
    EXPECT2(underline_of(s.find("#hbar").item(), under), "the underline was found");
    EXPECT2(fabsf(cx(under) - cx(t2)) < 2.0f && fabsf(under.w - t2.w) < 2.0f,
            "the underline is under tab 2 " + rs(t2) + ", got " + rs(under));
}

// currentIndex -1 (expected: no current tab) draws no underline beside the bar.
DIL_TEST(ControlsPass5, tab_bar_no_current_no_stray_underline)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect bar = s.find("#nbar").rect();
    dil::Rect under{};
    if (underline_of(s.find("#nbar").item(), under))
        EXPECT2(under.x >= bar.x - 0.5f && under.x + under.w <= bar.x + bar.w + 0.5f,
                "an underline, if any, is inside the bar " + rs(bar) + ", got " + rs(under));
}

// SpinBox: Up and Down step it while its editor has the focus.
DIL_TEST(ControlsPass5, spin_box_up_from_its_field)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    // frames, not settle(): a focused editor's caret blinks for good.
    s.tap("#sp");
    s.frames(10);
    s.key(dil::keys::Key_Up);
    s.frames(10);
    EXPECT_COMPARE((int)s->spVal(), 6);
}

// SpinBox bounds the value whichever way the range runs (from > to), and
// up goes toward `to` there (the effective step size).
DIL_TEST(ControlsPass5, spin_box_backwards_range)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->sprVal(), 5);
    s.call(&Probe::fn_sprFocus);
    s.key(dil::keys::Key_Up);
    EXPECT2(s.settle(), "the key settles");
    EXPECT_COMPARE((int)s->sprVal(), 4);
}

// the Tumbler keeps a currentIndex written before its model has rows
// (as a pending index) and applies it when they come.
DIL_TEST(ControlsPass5, tumbler_index_survives_late_model)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_tumLoad);
    EXPECT2(s.settle(), "the model settles");
    EXPECT_COMPARE((int)s->tumIdx(), 5);
}

// AbstractButton: a press that said pressAndHold is not a click, and a
// checkable button is not toggled by it.
DIL_TEST(ControlsPass5, round_button_hold_does_not_toggle)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.long_press("#rb");
    EXPECT2(s.settle(), "the hold settles");
    EXPECT_COMPARE((int)s->rbHolds(), 1);
    EXPECT2(!s->rbOn(), "the hold did not toggle it");
}

// the Menu.popup(x, y): "a coordinate relative to its parent item" -- here
// an Item at (100, 500), so the menu's corner lands near (110, 510).
DIL_TEST(ControlsPass5, menu_popup_xy_is_parent_relative)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_popAt);
    EXPECT2(s.settle(), "the menu opens");
    const dil::Rect r = s.find("#popItem").rect();
    EXPECT2(r.w > 0.0f, "the menu row was found");
    EXPECT2(r.x > 100.0f && r.y > 500.0f,
            "the menu opened at its parent's (10, 10), near (110, 510); row at " + rs(r));
}

// A BusyIndicator whose parent is hidden draws nothing, so the screen goes
// idle (the scene graph renders nothing for it either).
DIL_TEST(ControlsPass5, hidden_busy_indicator_lets_the_screen_idle)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_busyStart);
    EXPECT2(s.settle(300), "the screen still settles with the hidden spinner running");
}

// ---- the APIs added after the review -----------------------------------------

// TextField is a TextInput: its validator refuses what cannot become
// acceptable (a letter; a third digit past top 99).
DIL_TEST(ControlsPass5, text_field_validator)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_tfvFocus);
    s.frames(5);
    s.type("1a23");
    s.frames(5);
    EXPECT2(s->tfvText() == "12", "the validator kept '12' (got '" + std::string(s->tfvText()) + "')");
    EXPECT2(s->tfvOk(), "and it is acceptable");
}

// MenuItems in a ButtonGroup are radio choices: picking one unchecks the
// other, and picking the checked one leaves it on.
DIL_TEST(ControlsPass5, menu_items_in_a_group)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_sortOpen);
    EXPECT2(s.settle(), "the menu opens");
    s.tap("#sortDate");
    EXPECT2(s.settle(), "the pick settles");
    EXPECT2(s->byDate() && !s->byName(), "Date is the one checked");
    s.call(&Probe::fn_sortOpen);
    EXPECT2(s.settle(), "the menu opens again");
    s.tap("#sortDate");
    EXPECT2(s.settle(), "the pick settles");
    EXPECT2(s->byDate(), "picking the checked one leaves it checked");
}

DIL_TEST(ControlsPass5, menu_and_drawer_about_to_show_hide)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_shyOpen);
    EXPECT2(s.settle(), "the menu opens");
    EXPECT_COMPARE((int)s->menuShows(), 1);
    s.tap("#shyItem");
    EXPECT2(s.settle(), "the pick settles");
    EXPECT_COMPARE((int)s->menuHides(), 1);
    s.call(&Probe::fn_shyOpen);
    EXPECT2(s.settle(), "the menu opens again");
    s.key(dil::keys::Key_Escape);
    EXPECT2(s.settle(), "Escape settles");
    EXPECT_COMPARE((int)s->menuShows(), 2);
    EXPECT_COMPARE((int)s->menuHides(), 2);

    s.call(&Probe::fn_drwOpen);
    EXPECT2(s.settle(), "the drawer opens");
    EXPECT_COMPARE((int)s->drawerShows(), 1);
    s.call(&Probe::fn_drwClose);
    EXPECT2(s.settle(), "the drawer closes");
    EXPECT_COMPARE((int)s->drawerHides(), 1);
    EXPECT_COMPARE((int)s->drawerShows(), 1);
}

DIL_TEST(ControlsPass5, stack_view_clear_pop_to_get_current)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->stkDepth(), 1);
    EXPECT2(s->stkTopIs0() && !s->stkEmpty(), "page 0 is current");
    s.call(&Probe::fn_stkPushTwo);
    EXPECT2(s.settle(), "the pushes settle");
    EXPECT_COMPARE((int)s->stkDepth(), 3);
    EXPECT2(s->stkTopIs2(), "page 2 is current");
    EXPECT2(s->stkGet1(), "get(1) is page 1");
    s.call(&Probe::fn_stkPopTo0);
    EXPECT2(s.settle(), "the pop settles");
    EXPECT_COMPARE((int)s->stkDepth(), 1);
    EXPECT2(s->stkTopIs0(), "back on page 0");
    s.call(&Probe::fn_stkClear);
    EXPECT2(s.settle(), "the clear settles");
    EXPECT_COMPARE((int)s->stkDepth(), 0);
    EXPECT2(s->stkEmpty() && !s->stkTopIs0(), "empty, nothing current");
}
