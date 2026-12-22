// the reference compatibility review (2026-10-10): run-time probes. Each check states
// what is expected; a failure at review time is a finding.
// See compat-1010-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir compat-1010 -Dil compat-1010-probe.dil -Cpp compat_1010_dtest.cpp
//   ... -Style material2
#include "compat-1010-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"

#include <math.h>

#include <string>

using dil::test::Screen;
using Probe = ui::CompatProbe1010;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string num(float v) { return std::to_string(v); }

std::string box(const dil::Rect& r)
{
    return num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h);
}

} // namespace

// `width: 30; height: 20` is the size, whatever the implicit size.
DIL_TEST(Compat1010, written_size_is_not_clamped)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#bsm").rect();
    const dil::Rect c = s.find("#csm").rect();
    const dil::Rect w = s.find("#ssm").rect();
    EXPECT2(fabsf(b.w - 30.0f) <= 0.5f && fabsf(b.h - 20.0f) <= 0.5f,
            "Button { width: 30; height: 20 } is " + box(b) + " (expected: 30x20)");
    EXPECT2(fabsf(c.h - 20.0f) <= 0.5f, "CheckBox { height: 20 } is " + box(c) + " (expected: 20 tall)");
    EXPECT2(fabsf(w.h - 20.0f) <= 0.5f, "Switch { height: 20 } is " + box(w) + " (expected: 20 tall)");
}

// Control.mirrored is the item's effective LayoutMirroring.
DIL_TEST(Compat1010, layout_mirroring_mirrors_controls)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s->cbmMirrored(), "a CheckBox under LayoutMirroring.enabled + childrenInherit has mirrored = "
            + std::string(s->cbmMirrored() ? "true" : "false") + " (expected: true)");
}

// a lone RadioButton (autoExclusive: false, no group) toggles off.
DIL_TEST(Compat1010, non_exclusive_radio_unchecks)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(s->rnxChecked(), "it starts checked");
    const dil::Rect r = s.find("#rnx").rect();
    s.tap(r.x + 12.0f, r.y + r.h * 0.5f);
    s.frames(5);
    EXPECT2(!s->rnxChecked(), "a click on a checked RadioButton with autoExclusive: false leaves it "
            + std::string(s->rnxChecked() ? "checked" : "unchecked") + " (expected: unchecked)");
}

// Drawer.width is the drawer's own width.
DIL_TEST(Compat1010, drawer_width_is_the_panel)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_openDrawer);
    s.advance(600);
    s.frames(5);
    const dil::Rect r = s.find("#dwr").rect();
    EXPECT2(r.w <= 123.5f && r.w > 60.0f,
            "a Drawer written width: 123 holds content " + box(r) + " (Theme.drawerWidth "
            + num(ui::Theme::drawerWidth()) + "); expected: the drawer is 123 wide");
    s.call(&Probe::fn_closeDrawer);
    s.advance(600);
}

// Menu.width is the menu's width.
DIL_TEST(Compat1010, menu_width_is_the_menu)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_openMenu);
    s.frames(5);
    const dil::Rect r = s.find("#mwi").rect();
    EXPECT2(r.w >= 300.0f,
            "a MenuItem in a Menu written width: 380 is " + box(r) + " (Theme.menuWidth "
            + num(ui::Theme::menuWidth()) + "); expected: about 380 less the paddings");
    s.call(&Probe::fn_closeMenu);
}

// qquicktooltip.cpp: delay = 0, timeout = -1.
DIL_TEST(Compat1010, tool_tip_defaults)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(fabsf((float)s->tipDelay()) <= 0.01f, "ToolTip.delay defaults to " + num((float)s->tipDelay()) + " (expected: 0)");
    EXPECT2((float)s->tipTimeout() < 0.0f, "ToolTip.timeout defaults to " + num((float)s->tipTimeout()) + " (expected: -1, stays up)");
}

// a Popup with no x/y sits at its parent's (0, 0).
DIL_TEST(Compat1010, popup_without_position_opens_at_parent_origin)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_openPopup);
    s.frames(5);
    const dil::Rect r = s.find("#pdr").rect();
    EXPECT2(fabsf(r.x - 200.0f) <= 2.0f && fabsf(r.y - 300.0f) <= 2.0f,
            "a Popup with no x/y under an item at 200,300 shows its content at " + box(r)
            + " (expected: at the parent's top-left, 200,300)");
    s.call(&Probe::fn_closePopup);
}

// each RangeSlider handle is a Tab stop; the keys move the focused one.
DIL_TEST(Compat1010, range_slider_second_handle_by_keyboard)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_focusRange);
    s.frames(3);
    EXPECT2(s->rsFocused(), "the range slider has focus");
    s.key(dil::keys::Key_Right);
    s.frames(3);
    EXPECT2(fabsf((float)s->rsFirst() - 3.0f) <= 0.01f, "Right moves the first handle: " + num((float)s->rsFirst()));
    s.key(dil::keys::Key_Tab);
    s.frames(3);
    s.key(dil::keys::Key_Left);
    s.frames(3);
    EXPECT2(fabsf((float)s->rsSecond() - 7.0f) <= 0.01f,
            "Tab then Left moves the second handle: second = " + num((float)s->rsSecond())
            + ", focus on the next button: " + (s->afterFocused() ? "yes" : "no") + " (expected: 7)");
}

// TabBar keeps tabs at their implicit width and flicks when they overflow.
DIL_TEST(Compat1010, overflowing_tabs_keep_their_width)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect t = s.find("#to1").rect();
    EXPECT2(t.w >= 70.0f, "the first of six long tabs in a 300 bar is " + box(t)
            + " wide (expected: its implicit width, the bar flickable)");
}
