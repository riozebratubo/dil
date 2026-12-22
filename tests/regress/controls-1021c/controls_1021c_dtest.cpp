// Controls review PASS 20 (2026-10-21). See controls-1021c-probe.dil for the
// screen and findings.md for the results.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1021c -Dil controls-1021c-probe.dil -Cpp controls_1021c_dtest.cpp
#include "controls-1021c-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_flick.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_a11y.h"

#include <math.h>
#include <string>
#include <vector>

using dil::test::Screen;
using Probe = ui::ControlsProbe1021c;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;   // px == dp
    o.dt     = 1.0f / 60.0f;
    return o;
}

std::string num(double v) { return std::to_string(v); }

// A vertical ScrollBar written into the tree (a `parent:` puts it there).
const dil::ScrollBar* bar_in(const dil::Item* it)
{
    if (!it)
        return nullptr;
    if (const auto* b = dynamic_cast<const dil::ScrollBar*>(it))
        if (b->vertical())
            return b;
    if (const std::vector<dil::Item*>* k = it->child_list())
        for (const dil::Item* ch : *k)
            if (const dil::ScrollBar* b = bar_in(ch))
                return b;
    return nullptr;
}

// The Flickable a vertical ScrollBar is attached to: the bar sits along its
// right edge (dil_scrollbar.cpp), and is not one of its children.
const dil::Flickable* barred_in(const dil::Item* it)
{
    if (!it)
        return nullptr;
    if (const auto* f = dynamic_cast<const dil::Flickable*>(it))
        if (f->has_bar(true))
            return f;
    if (const std::vector<dil::Item*>* k = it->child_list())
        for (const dil::Item* ch : *k)
            if (const dil::Flickable* f = barred_in(ch))
                return f;
    return nullptr;
}

} // namespace

DIL_TEST(ControlsPass20, color_inputs_hex_keeps_alpha)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_ciTypeHex);
    s.frames(3);
    EXPECT2(fabs(s->ciAlpha() - 0.5) < 0.01,
            "\"#ff0000\" typed into ColorInputs at alpha 0.5: alpha now " + num(s->ciAlpha()) + "; want 0.5");
}

DIL_TEST(ControlsPass20, button_group_check_state_written_checks_all)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_grpAll);
    s.frames(3);
    EXPECT2(s->c1On() && s->c2On(), "grp.checkState = Dil.Checked: buttons " + num(s->c1On()) + ","
            + num(s->c2On()) + "; want both checked");
    s.call(&Probe::fn_grpNone);
    s.frames(3);
    EXPECT2(!s->c1On() && !s->c2On(), "grp.checkState = Dil.Unchecked: buttons " + num(s->c1On()) + ","
            + num(s->c2On()) + "; want both unchecked");
}

DIL_TEST(ControlsPass20, code_view_scroll_bar_inside_view)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Item* cv = s.find("#cv").item();
    const dil::Flickable* f = barred_in(cv);
    EXPECT2(f != nullptr, "CodeView has a vertical ScrollBar");
    if (!f)
        return;
    const float right = cv->frame.x + cv->frame.w;
    // A bar of the tree's own is where it is drawn; an attached one rides
    // its Flickable's right edge.
    const dil::ScrollBar* bar = bar_in(cv);
    const float edge = bar ? bar->frame.x + bar->frame.w : f->frame.x + f->frame.w;
    EXPECT2(bar != nullptr, "CodeView's ScrollBar is written into the view (parent: control)");
    if (bar)
        EXPECT2(bar->frame.x >= cv->frame.x && bar->frame.w > 0.0f,
                "CodeView's ScrollBar at x " + num(bar->frame.x) + ", " + num(bar->frame.w) + " wide");
    EXPECT2(edge <= right + 0.5f,
            "CodeView's vertical ScrollBar rides the right edge of a list " + num(f->frame.w)
            + " px wide, at x " + num(edge) + "; the view ends at " + num(right));
}

//-----------------------------------------------------------------------------
// The fixes' own checks.
using Fix = ui::ControlsProbe1021cFix;

DIL_TEST(ControlsPass20Fix, select_all_parent_box_drives_group_both_ways)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("text:'Parent'");
    s.settle();
    EXPECT2(s->k1On() && s->k2On() && s->parentState() == 2,
            "parent tapped: children " + num(s->k1On()) + "," + num(s->k2On()) + ", parent state "
            + num(s->parentState()) + "; want 1,1 and 2");
    s.tap("text:'Child two'");
    s.settle();
    EXPECT2(s->k1On() && !s->k2On() && s->parentState() == 1,
            "child two unchecked: children " + num(s->k1On()) + "," + num(s->k2On()) + ", parent state "
            + num(s->parentState()) + "; want 1,0 and 1 (partial)");
    s.tap("text:'Parent'");
    s.settle();
    EXPECT2(s->k1On() && s->k2On() && s->parentState() == 2,
            "partial parent tapped: children " + num(s->k1On()) + "," + num(s->k2On()) + ", parent state "
            + num(s->parentState()) + "; want 1,1 and 2");
    s.tap("text:'Parent'");
    s.settle();
    EXPECT2(!s->k1On() && !s->k2On() && s->parentState() == 0,
            "parent tapped again: children " + num(s->k1On()) + "," + num(s->k2On()) + ", parent state "
            + num(s->parentState()) + "; want 0,0 and 0");
}

DIL_TEST(ControlsPass20Fix, range_slider_tab_reaches_second_handle)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Fix::fn_rsFocus);
    s.frames(2);
    s.key(dil::keys::Key_Right);
    s.frames(2);
    EXPECT2(s->rsFirst() == 3 && s->rsSecond() == 8, "Right on a focused RangeSlider 2..8: "
            + num(s->rsFirst()) + ".." + num(s->rsSecond()) + "; want 3..8");
    s.key(dil::keys::Key_Tab);
    s.frames(2);
    EXPECT2(!s->afterFocused(), "the first Tab stays in the RangeSlider (on its second handle)");
    s.key(dil::keys::Key_Right);
    s.frames(2);
    EXPECT2(s->rsFirst() == 3 && s->rsSecond() == 9, "Tab, Right: " + num(s->rsFirst()) + ".."
            + num(s->rsSecond()) + "; want 3..9");
    s.key(dil::keys::Key_Backtab);
    s.key(dil::keys::Key_Left);
    s.frames(2);
    EXPECT2(s->rsFirst() == 2 && s->rsSecond() == 9, "Backtab, Left: " + num(s->rsFirst()) + ".."
            + num(s->rsSecond()) + "; want 2..9");
    s.key(dil::keys::Key_Tab);
    s.key(dil::keys::Key_Tab);
    s.frames(2);
    s.key(dil::keys::Key_Right);
    s.frames(2);
    EXPECT2(s->afterFocused(), "a second Tab leaves the RangeSlider for the CheckBox after it (then Right gave "
            + num(s->rsFirst()) + ".." + num(s->rsSecond()) + ")");
}

DIL_TEST(ControlsPass20Fix, picker_slider_key_steps_from_end)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Fix::fn_psFocus);
    s.frames(2);
    s.key(dil::keys::Key_Left);
    s.frames(2);
    EXPECT2(fabs(s->psPos() - 0.9) < 0.001, "Left on a PickerSlider at 1: " + num(s->psPos()) + "; want 0.9");
}

DIL_TEST(ControlsPass20Fix, code_view_overlapping_spans_draw_once)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    std::string t;
    s.call_with([&](Fix& f, const dil::Ctx& c) { t = f.fn_cvpText(c); });
    EXPECT2(t == "abcdef", "pieces of \"abcdef\" with spans 0+4, 2+3, 5+9 read \"" + t + "\"");
}

DIL_TEST(ControlsPass20Fix, piano_no_octaves_and_hidden_alpha)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    int n = 0;
    s.call_with([&](Fix& f, const dil::Ctx& c) { n = f.fn_pkNote(c); });
    EXPECT2(n == -1, "noteAt on a PianoKeyboard with no octaves: " + num(n) + "; want -1");
    s.call(&Fix::fn_ci9Type);
    s.frames(2);
    EXPECT2(fabs(s->ci9Alpha() - 0.5) < 0.01, "\"#ffff0000\" without showAlpha: alpha " + num(s->ci9Alpha())
            + "; want 0.5 (the alpha digits are not shown, so not read)");
}

#if DIL_ACCESSIBILITY
namespace {
const dil::a11y::Node* named(const std::vector<dil::a11y::Node>& v, const std::string& name)
{
    for (const dil::a11y::Node& n : v)
        if (n.name == name)
            return &n;
    return nullptr;
}
} // namespace

DIL_TEST(ControlsPass20Fix, adjust_reaches_each_handle_and_axis)
{
    Screen<Fix> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    std::vector<dil::a11y::Node> v = dil::a11y::tree(s.root());
    auto adjust = [&](const char* name, int dir) {
        const dil::a11y::Node* n = named(v, name);
        if (!n || !n->adjustable)
            return false;
        const void* it = n->item;
        bool took = false;
        s.call_with([&](Fix&, const dil::Ctx& c) { took = dil::a11y::adjust_item(c, s.root(), it, dir); });
        s.frames(2);
        v = dil::a11y::tree(s.root());
        return took;
    };
    EXPECT2(adjust("Range end", 1) && s->rsSecond() == 9 && s->rsFirst() == 2,
            "adjust +1 on \"Range end\": " + num(s->rsFirst()) + ".." + num(s->rsSecond()) + "; want 2..9");
    EXPECT2(adjust("Range start", -1) && s->rsFirst() == 1,
            "adjust -1 on \"Range start\": " + num(s->rsFirst()) + "; want 1");
    EXPECT2(adjust("Lightness", 1) && fabs(s->slL() - 0.6) < 0.001 && fabs(s->slS() - 0.5) < 0.001,
            "adjust +1 on \"Lightness\": s " + num(s->slS()) + ", l " + num(s->slL()) + "; want 0.5, 0.6");
    EXPECT2(adjust("Saturation", -1) && fabs(s->slS() - 0.4) < 0.001,
            "adjust -1 on \"Saturation\": s " + num(s->slS()) + "; want 0.4");
    EXPECT2(named(v, "Hex") != nullptr, "the ColorInputs hex field is named \"Hex\"");
}
#endif
