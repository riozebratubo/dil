// Controls review PASS 21 (2026-10-21). See controls-1021e-probe.dil for the
// screen and findings.md for the results.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1021e -Dil controls-1021e-probe.dil -Cpp controls_1021e_dtest.cpp
#include "controls-1021e-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"

#include <math.h>
#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1021e;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;   // px == dp
    o.dt     = 1.0f / 60.0f;
    return o;
}

std::string num(double v) { return std::to_string(v); }

std::string rect_s(const dil::Rect& r)
{
    return "(" + num(r.x) + ", " + num(r.y) + ", " + num(r.w) + " x " + num(r.h) + ")";
}

} // namespace

DIL_TEST(ControlsPass21, split_view_orientation_flip_stacks_panes)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect a0 = s.find("#sp1").rect();
    EXPECT2(fabsf(a0.w - 100.0f) <= 1.0f, "horizontal: the first pane is " + num(a0.w) + " wide; it asked for 100");
    s.call(&Probe::fn_splitVertical);
    s.settle();
    const dil::Rect a = s.find("#sp1").rect();
    const dil::Rect b = s.find("#sp2").rect();
    EXPECT2(fabsf(a.w - 300.0f) <= 1.0f && fabsf(a.h - 60.0f) <= 1.0f && b.y >= a.y + a.h - 0.5f,
            "orientation Dil.Vertical at run time: first pane " + rect_s(a) + ", second " + rect_s(b)
            + "; want the first 300 x 60 with the second under it");
}

DIL_TEST(ControlsPass21, split_view_takes_preferred_size_after_flip)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_splitVertical);
    s.settle();
    s.call(&Probe::fn_splitAsk);
    s.settle();
    const dil::Rect a = s.find("#sp1").rect();
    EXPECT2(fabsf(a.h - 120.0f) <= 1.0f,
            "after the flip, sp1.SplitView.preferredHeight = 120: the pane is " + rect_s(a) + "; want 120 tall");
}

DIL_TEST(ControlsPass21, page_spacing_between_header_and_content)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect h = s.find("#pgHead").rect();
    const dil::Rect c = s.find("#pgBody").rect();
    EXPECT2(fabsf(c.y - (h.y + h.h + 10.0f)) <= 0.5f,
            "Page { spacing: 10 }: header " + rect_s(h) + ", content " + rect_s(c)
            + "; it puts the content 10 under the header");
}

DIL_TEST(ControlsPass21, group_box_content_fills_given_height)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect g = s.find("#gb").rect();
    const dil::Rect c = s.find("#gbBody").rect();
    const float want = g.y + g.h - (float)s->gbBottomPad();
    EXPECT2(fabsf(c.y + c.h - want) <= 1.0f,
            "GroupBox { height: 200 }: box " + rect_s(g) + ", content " + rect_s(c)
            + "; want the content to end at " + num(want) + " (the box less its bottom padding)");
}

DIL_TEST(ControlsPass21, pane_content_fills_given_height)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect g = s.find("#pn").rect();
    const dil::Rect c = s.find("#pnBody").rect();
    const float want = g.y + g.h - (float)s->pnBottomPad();
    EXPECT2(fabsf(c.y + c.h - want) <= 1.0f,
            "Pane { height: 200 }: box " + rect_s(g) + ", content " + rect_s(c) + "; want it to end at " + num(want));
}

DIL_TEST(ControlsPass21, text_field_floating_label_stays_inside)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    if (!s->floats())
    {
        EXPECT2(true, "this style floats no label: skipped");
        return;
    }
    const dil::Rect f = s.find("#tf").rect();
    const dil::Rect l = s.find("text:'Search for books, authors and series'").rect();
    const float edge = f.x + f.w - (float)s->tfRightPad();
    EXPECT2(l.x + l.w <= edge + 0.5f,
            "a 150 wide TextField's resting label is " + rect_s(l) + ", ending at " + num(l.x + l.w)
            + "; the field's text room ends at " + num(edge) + " (it elides it there)");
}

DIL_TEST(ControlsPass21, round_button_short_label_is_size_tall)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#rb").rect();
    const float size = (float)s->rbSize();
    EXPECT2(fabsf(r.h - size) <= 0.5f && fabsf(r.w - size) <= 0.5f,
            "RoundButton { text: \"+\" } is " + rect_s(r) + "; want " + num(size) + " square (its size)");
}

//-----------------------------------------------------------------------------
// The fixes' own checks.
using Fix = ui::ControlsProbe1021eFix;

DIL_TEST(ControlsPass21Fix, menu_bar_item_opens_its_menu)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#mbFile");
    s.settle();
    EXPECT2(s->fileOpen(), "a MenuBarItem with no onClicked, tapped: its Menu is open");
}

DIL_TEST(ControlsPass21Fix, menu_bar_hover_switches_menus)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#mbFile");
    s.settle();
    const dil::Rect e = s.find("#mbEdit").rect();
    s.hover(e.x + e.w * 0.5f - 6.0f, e.y + e.h * 0.5f);
    s.hover(e.x + e.w * 0.5f, e.y + e.h * 0.5f);
    s.settle();
    EXPECT2(s->editHover(), "the mouse over Edit: hovered " + num(s->editHover()));
    EXPECT2(s->editOpen() && !s->fileOpen(), "File open, the mouse onto Edit: edit open " + num(s->editOpen())
            + ", file open " + num(s->fileOpen()) + "; want Edit's menu in File's place");
}

DIL_TEST(ControlsPass21Fix, menu_bar_arrows_move_between_menus)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#mbFile");
    s.settle();
    s.key(dil::keys::Key_Right);
    s.settle();
    EXPECT2(s->editOpen() && !s->fileOpen() && s->editIndex() == 0,
            "Right in File's menu: edit open " + num(s->editOpen()) + ", file open " + num(s->fileOpen())
            + ", edit row " + num(s->editIndex()) + "; want Edit's menu, first row lit");
    s.key(dil::keys::Key_Left);
    s.settle();
    EXPECT2(s->fileOpen() && !s->editOpen(), "Left back: File's menu again");
}

DIL_TEST(ControlsPass21Fix, alt_and_f10_put_keys_on_bar)
{
    Screen<Fix> s(opts());
    s.frames(20);
    s.call(&Fix::fn_focusField);
    EXPECT2(s->fldFocus(), "the field has the keyboard");
    s.key_down(dil::keys::Key_Alt, dil::keys::AltModifier);
    s.key_up(dil::keys::Key_Alt, 0);
    s.frames(20);
    EXPECT2(s->fileFocus(), "Alt tapped: the keyboard on File (" + num(s->fileFocus()) + ")");
    s.key(dil::keys::Key_Right);
    s.frames(20);
    EXPECT2(s->editFocus(), "Right on the bar: the keyboard on Edit (" + num(s->editFocus()) + ")");
    s.key(dil::keys::Key_Escape);
    s.frames(20);
    EXPECT2(s->fldFocus() && !s->editFocus(), "Escape on the bar: the field has the keyboard back ("
            + num(s->fldFocus()) + ")");
    s.key(dil::keys::Key_F10);
    s.frames(20);
    EXPECT2(s->fileFocus(), "F10: the keyboard on File (" + num(s->fileFocus()) + ")");
    s.key(dil::keys::Key_Down);
    s.frames(20);
    EXPECT2(s->fileOpen(), "Down on File: its menu open");
    s.key(dil::keys::Key_Escape);
    s.frames(20);
    EXPECT2(!s->fileOpen() && s->fldFocus(), "Escape in the menu: closed (" + num(!s->fileOpen())
            + "), the field has the keyboard back (" + num(s->fldFocus()) + ")");
    // Ctrl held with Alt is no tap (AltGr).
    s.key_down(dil::keys::Key_Alt, dil::keys::AltModifier | dil::keys::ControlModifier);
    s.key_up(dil::keys::Key_Alt, dil::keys::ControlModifier);
    s.frames(20);
    EXPECT2(s->fldFocus(), "Ctrl+Alt let go: the field keeps the keyboard");
}

DIL_TEST(ControlsPass21Fix, tab_buttons_outside_a_bar_are_exclusive)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#tx2");
    s.settle();
    EXPECT2(s->tx2On() && !s->tx1On(), "Two tapped: one " + num(s->tx1On()) + ", two " + num(s->tx2On())
            + "; want only Two");
    s.tap("#tx2");
    s.settle();
    EXPECT2(s->tx2On(), "Two tapped again stays on");
}

DIL_TEST(ControlsPass21Fix, group_box_takes_background_element)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect g = s.find("#gbx").rect();
    const dil::Rect b = s.find("#gbxBg").rect();
    EXPECT2(b.w > 290.0f && b.y > g.y && fabsf(b.y + b.h - (g.y + g.h)) <= 1.0f,
            "GroupBox { background: Rectangle }: box " + rect_s(g) + ", background " + rect_s(b)
            + "; want it under the title, to the box's foot");
}


// Found while fixing: a Menu opened by a click heard no keys in any screen
// whose input session is not the main window's (a Window's, a test's).
DIL_TEST(ControlsPass21Fix, menu_opened_by_click_hears_arrows)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#plainBtn");
    s.settle();
    s.key(dil::keys::Key_Down);
    s.settle();
    EXPECT2(s->plainOpen() && s->plainIndex() == 0,
            "Button tapped, its Menu open (" + num(s->plainOpen()) + "), Down: row " + num(s->plainIndex()) + "; want 0");
}
