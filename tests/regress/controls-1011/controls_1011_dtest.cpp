// Controls review PASS 17 (2026-10-11): orthogonality of sizes, edges and UX,
// probed. Each check states the expected behaviour (Material sources) or the
// rule every style should keep. A failure at review time is a finding (see
// findings.md). See controls-1011-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1011 -Dil controls-1011-probe.dil -Cpp controls_1011_dtest.cpp
//   ... -Style material2 | simple | fluent | cupertino | materialyou
#include "controls-1011-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"

#include <math.h>
#include <stdio.h>

#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1011;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 1000.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string num(float v) { return std::to_string(v); }

std::string box(const dil::Rect& r)
{
    return num(r.x) + "," + num(r.y) + " " + num(r.w) + "x" + num(r.h);
}

std::string hex(uint32_t c)
{
    char b[16];
    snprintf(b, sizeof b, "%08x", c);
    return b;
}

// Whether this build's Theme is the material2 one (the only style that
// insets a Button 6 dp for its shadow).
bool is_material2() { return fabsf(ui::Theme::buttonInset() - 6.0f) < 0.01f; }

} // namespace

// The row-look SpinBox (material, materialyou, simple) is a Row of a "-"
// Button, the field and a "+" Button, centred in the control. The field is
// textFieldMinHeight tall and the Buttons buttonHeight, and a Row lays its
// children out from its top (Row does too): the - and + sit above the
// number's middle by half the difference. SpinBox centres its indicators
// (y: topPadding + (availableHeight - height) / 2).
DIL_TEST(ControlsPass17, spin_box_row_look_centres_its_buttons_on_the_number)
{
    if (ui::Theme::spinBoxOutlined()) { EXPECT2(true, "the outlined look: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect sp = s.find("#spn").rect();
    const dil::Rect mi = s.find("text:'-'").rect();
    const float want = sp.y + sp.h * 0.5f;
    const float got  = mi.y + mi.h * 0.5f;
    EXPECT2(fabsf(got - want) <= 1.0f,
            "the - of a SpinBox is centred at y " + num(got) + "; the control's middle is " + num(want)
            + " (SpinBox " + box(sp) + ", '-' " + box(mi) + ")");
}

// A CheckBox, a RadioButton and a Switch with the same label stand the same
// height: material2 gives all three 48 (indicator + 2 * verticalPadding, or
// the label + paddings, whichever is more), so a settings column lines up.
// material2's Switch is 35 by the own numbers (it sizes by the label line),
// so the Switch is only held to the others where the style gives it the
// touch target.
DIL_TEST(ControlsPass17, check_box_radio_button_and_switch_share_a_height)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect cb = s.find("#cbx").rect();
    const dil::Rect rb = s.find("#rbx").rect();
    const dil::Rect sw = s.find("#swx").rect();
    EXPECT2(fabsf(cb.h - rb.h) <= 0.5f,
            "a CheckBox is " + num(cb.h) + " tall beside a RadioButton of " + num(rb.h)
            + " with the same label (CheckBox " + box(cb) + ", RadioButton " + box(rb) + ")");
    if (ui::Theme::switchMinHeight() >= ui::Theme::touchTarget() - 0.01f)
        EXPECT2(fabsf(cb.h - sw.h) <= 0.5f,
                "a CheckBox is " + num(cb.h) + " tall beside a Switch of " + num(sw.h)
                + " (Switch " + box(sw) + ")");
    else
        EXPECT2(true, "this style sizes a Switch by its label, as material2 does: the Switch is not held to the others");
}

// A CheckBox or a RadioButton with no text centres its box in its own width,
// as the does (indicator x: leftPadding + (availableWidth - width) / 2): the
// state layer round the box and the area a finger presses then agree. One
// whose box sits against one edge draws its halo past the other.
DIL_TEST(ControlsPass17, bare_check_box_and_radio_button_centre_their_box)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect cb = s.find("#cbb").rect();
    const dil::Rect rb = s.find("#rbb").rect();
    const float cbMid = (float)s->cbbIndX() + (float)s->cbbIndW() * 0.5f;
    const float rbMid = (float)s->rbbIndX() + (float)s->rbbIndW() * 0.5f;
    EXPECT2(fabsf(cbMid - cb.w * 0.5f) <= 0.5f,
            "a bare CheckBox's box is centred at x " + num(cbMid) + " in a control " + num(cb.w)
            + " wide (middle " + num(cb.w * 0.5f) + "); it centres it");
    EXPECT2(fabsf(rbMid - rb.w * 0.5f) <= 0.5f,
            "a bare RadioButton's ring is centred at x " + num(rbMid) + " in a control " + num(rb.w)
            + " wide (middle " + num(rb.w * 0.5f) + "); it centres it");
}

// Every the reference delegate is max(background, content + paddings): a CheckDelegate,
// a SwipeDelegate and a MenuItem given a 60 px face grow as an ItemDelegate
// does, rather than keeping the row's minimum and running the text out of it.
DIL_TEST(ControlsPass17, check_swipe_and_menu_rows_grow_with_their_font_like_an_item_delegate)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect id = s.find("#idb").rect();
    const dil::Rect cd = s.find("#cdb").rect();
    const dil::Rect sd = s.find("#sdb").rect();
    const dil::Rect in = s.find("#idn").rect();
    EXPECT2(id.h > in.h + 0.5f,
            "the control: an ItemDelegate with a 60 px face (" + num(id.h) + ") is taller than one with the default ("
            + num(in.h) + ")");
    EXPECT2(fabsf(cd.h - id.h) <= 0.5f,
            "a CheckDelegate with a 60 px face is " + num(cd.h) + " tall; an ItemDelegate with the same face is "
            + num(id.h) + " (expected: both are content + paddings)");
    EXPECT2(fabsf(sd.h - id.h) <= 0.5f,
            "a SwipeDelegate with a 60 px face is " + num(sd.h) + " tall; an ItemDelegate with the same face is "
            + num(id.h));
    s.call(&Probe::fn_openMenu);
    EXPECT2(s.settle(), "the menu settles");
    EXPECT2(s->menuOpened(), "the menu is open");
    const dil::Rect mb = s.find("#mib").rect();
    const dil::Rect mn = s.find("#min").rect();
    EXPECT2(mb.h > mn.h + 0.5f,
            "a MenuItem with a 60 px face is " + num(mb.h) + " tall beside one with the default of " + num(mn.h)
            + " (the MenuItem: content + 2 * verticalPadding)");
}

// A TabButton outside a TabBar is a plain checkable button of its style's tab
// height (TabButton: 48 implicit); it does not fill whatever holds it.
DIL_TEST(ControlsPass17, tab_button_outside_a_bar_is_tab_height_tall)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect t = s.find("#lone").rect();
    EXPECT2(fabsf(t.h - ui::Theme::tabHeight()) <= 0.5f,
            "a TabButton in a 150 dp box is " + num(t.h) + " tall; Theme.tabHeight is " + num(ui::Theme::tabHeight())
            + " (" + box(t) + ")");
}

// In a style whose buttons are pills (buttonFullRound: the radius is half the
// height), a DelayButton given the same height as a Button beside it rounds
// the same way; one that keeps a fixed radius while the Button grows is a
// different shape in the same row. the own Material DelayButton is radius 2
// by design (its track look), so the material2 style is skipped.
DIL_TEST(ControlsPass17, delay_button_rounds_like_a_button_of_the_same_height)
{
    if (!ui::Theme::buttonFullRound()) { EXPECT2(true, "no pill buttons in this style: skipped"); return; }
    if (ui::Theme::delayBarHeight() > 0.0f) { EXPECT2(true, "the track-look DelayButton (radius 2 by design): skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#bt64").rect();
    const dil::Rect d = s.find("#db64").rect();
    EXPECT2(fabsf(b.h - d.h) <= 0.5f, "both stand 64 tall (" + box(b) + ", " + box(d) + ")");
    EXPECT2(fabsf((float)s->bt64Radius() - (float)s->db64Radius()) <= 0.5f,
            "a 64 dp Button rounds by " + num((float)s->bt64Radius()) + "; a 64 dp DelayButton by "
            + num((float)s->db64Radius()));
}

// A disabled checked ToolButton (a toolbar toggle that is on but cannot be
// changed now) still shows it is on: M3's disabled selected icon button keeps
// a 12% container, WinUI's a dimmed fill, iOS a dimmed tint. material2
// draws a disabled ToolButton's label in hintTextColor whatever `checked`
// says, so the style that fills no checked toggle (material2) is skipped.
DIL_TEST(ControlsPass17, disabled_checked_tool_button_still_differs_from_an_unchecked_one)
{
    if ((ui::Theme::flatCheckedButtonColor().u32() >> 24) == 0u)
    {
        EXPECT2(true, "this style gives a checked toggle no fill (material2): skipped");
        return;
    }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const uint32_t onFill = s->tbOnFill().u32(), offFill = s->tbOffFill().u32();
    const uint32_t onInk = s->tbOnInk().u32(), offInk = s->tbOffInk().u32();
    EXPECT2(onFill != offFill || onInk != offInk,
            "a disabled checked ToolButton draws fill " + hex(onFill) + " ink " + hex(onInk)
            + "; a disabled unchecked one fill " + hex(offFill) + " ink " + hex(offInk) + " -- the same");
}

// A checked ItemDelegate is drawn on the highlight fill (DIL's rule: a checked
// row reads as a highlighted one); its ink should then be the highlight's ink
// too, as a highlighted row's is, or the fill and the text disagree.
DIL_TEST(ControlsPass17, checked_item_delegate_takes_the_highlight_ink_with_the_highlight_fill)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const uint32_t cFill = s->idcFill().u32(), hFill = s->idhFill().u32();
    const uint32_t cInk = s->idcInk().u32(), hInk = s->idhInk().u32();
    EXPECT2(cFill == hFill, "the control: a checked row's fill " + hex(cFill) + " is the highlighted row's " + hex(hFill));
    EXPECT2(cInk == hInk,
            "a checked row's ink is " + hex(cInk) + "; a highlighted row's is " + hex(hInk)
            + " (both sit on the highlight fill)");
}

// (fluent) WinUI's selected row is a rounded patch inset 4 dp from the row's
// sides with the accent pill at its left; DIL's fluent DelegateBackground draws
// that for a `highlighted` row. A checked row is handed the same highlight
// fill but not `highlighted`, so it is painted as a wash across the whole
// row: the two rows that read as one differ at their edges. Judged by the
// pixels in the row's first 3 dp (inside the patch's inset), where a
// highlighted row shows the surface and a checked one its fill.
DIL_TEST(ControlsPass17, fluent_checked_row_draws_the_highlight_patch_like_a_highlighted_row)
{
    if (fabsf(ui::Theme::switchWidth() - 40.0f) > 0.01f) { EXPECT2(true, "not the fluent style: skipped"); return; }
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::test::Bitmap c = s.grab("#pdc");
    dil::test::Bitmap h = s.grab("#pdh");
    EXPECT2(c.ok() && h.ok(), "both rows grab");
    int diff = 0, worst = 0;
    const int y = c.h / 2;
    for (int x = 0; x < 3 && x < c.w && x < h.w; ++x)
    {
        const uint8_t* p = &c.rgba[((size_t)y * c.w + x) * 4];
        const uint8_t* q = &h.rgba[((size_t)y * h.w + x) * 4];
        for (int i = 0; i < 3; ++i)
        {
            const int d = abs((int)p[i] - (int)q[i]);
            if (d > worst) worst = d;
        }
        if (worst >= 6) ++diff;
    }
    EXPECT2(diff == 0,
            "at the row's left edge (inside WinUI's 4 dp inset) a checked row and a highlighted row differ by up to "
            + num((float)worst) + " (the checked one is a wash across; the highlighted one the inset patch)");
}
