// Controls review PASS 19 (2026-10-21). See controls-1021b-probe.dil for the
// screen and findings.md for the results.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1021b -Dil controls-1021b-probe.dil -Cpp controls_1021b_dtest.cpp
#include "controls-1021b-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_a11y.h"
#include "dil/runtime/dil_text_edit.h"

#include <math.h>
#include <string>
#include <vector>

using dil::test::Screen;
using Probe = ui::ControlsProbe1021b;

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

// The SpinBox's own TextInput, found under it (its members are private).
const dil::TextInput* field_in(const dil::Item* it)
{
    if (!it)
        return nullptr;
    if (const auto* t = dynamic_cast<const dil::TextInput*>(it))
        return t;
    if (const std::vector<dil::Item*>* k = it->child_list())
        for (const dil::Item* ch : *k)
            if (const dil::TextInput* t = field_in(ch))
                return t;
    return nullptr;
}

} // namespace

// "5" in a 10..99 box, then Return: the header promises the number is clamped
// into the range (10), and the field shows the value again.
DIL_TEST(ControlsPass19, spin_box_out_of_range_typed_is_clamped_on_return)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#spa");
    s.key(dil::keys::Key_End);
    s.key(dil::keys::Key_Backspace);
    s.key(dil::keys::Key_Backspace);
    s.type("5");
    s.key(dil::keys::Key_Return);
    s.frames(3);
    const std::string shown = field_in(s.find("#spa").item())->text();
    EXPECT2(s->spaValue() == 10, "typed \"5\" into SpinBox { from: 10; to: 99 } and Return: value "
            + num(s->spaValue()) + "; want 10 (clamped)");
    EXPECT2(shown == std::to_string(s->spaValue()),
            "...the field shows \"" + shown + "\" while the value is " + num(s->spaValue()));
}

// A field emptied and left: the header says what is not a number goes back.
DIL_TEST(ControlsPass19, spin_box_cleared_field_goes_back_on_focus_loss)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#spa");
    s.key(dil::keys::Key_End);
    s.key(dil::keys::Key_Backspace);
    s.key(dil::keys::Key_Backspace);
    s.call(&Probe::fn_focusOther);
    s.frames(3);
    const std::string shown = field_in(s.find("#spa").item())->text();
    EXPECT2(shown == "50", "a cleared field left for another shows \"" + shown + "\"; the value is "
            + num(s->spaValue()));
}

// DelayButton::checkStateSet: progress follows `checked` written from
// outside, so a checked button is drawn full.
DIL_TEST(ControlsPass19, delay_button_checked_from_outside_is_full)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_dlyCheck);
    s.advance(500);
    EXPECT2(fabs(s->dlyProgress() - 1.0) < 0.001,
            "DelayButton checked from outside: progress " + num(s->dlyProgress()) + "; want 1");
}

#if DIL_ACCESSIBILITY
// The same text twice in a row ("Saved" after two saves): each toast is said.
DIL_TEST(ControlsPass19, repeated_toast_text_is_announced_again)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    std::vector<dil::a11y::Node> nodes;
    dil::a11y::Change            ch;
    dil::a11y::rebuild(s.root(), nodes, ch);
    s.call(&Probe::fn_tmTwice);
    int said = 0;
    for (int ms = 0; ms < 6000; ms += 50)
    {
        s.advance(50);
        dil::a11y::rebuild(s.root(), nodes, ch);
        // each saying counts: the two can land in one change ("Saved. Saved")
        for (size_t at = ch.announce.find("Saved"); at != std::string::npos; at = ch.announce.find("Saved", at + 1))
            ++said;
    }
    EXPECT2(said == 2, "two toasts \"Saved\" were announced " + num(said) + " times; want 2");
}
#endif

//-----------------------------------------------------------------------------
// The fixes' own checks (2026-10-21, after the review)
//-----------------------------------------------------------------------------

using Fix  = ui::ControlsProbe1021bFix;
using Menu = ui::ControlsProbe1021bMenu;

// the nextCheckState with tristate: (state + 1) % 3. A partial box the app
// set, without tristate, goes to Checked on a click; `checked` follows.
DIL_TEST(ControlsPass19Fixes, check_box_tristate)
{
    Screen<Fix> s(opts());
    s.frames(10);   // a running BusyIndicator never settles
    int seen[3] = { -1, -1, -1 };
    for (int i = 0; i < 3; ++i)
    {
        s.tap("#tri");
        s.frames(3);
        seen[i] = s->triState();
    }
    EXPECT2(seen[0] == 1 && seen[1] == 2 && seen[2] == 0,
            "tristate clicks went " + num(seen[0]) + ", " + num(seen[1]) + ", " + num(seen[2]) + "; want 1, 2, 0");
    EXPECT2(!s->triChecked(), "...and ends unchecked");
    EXPECT2(s->partState() == 1 && !s->partChecked(),
            "checkState: Dil.PartiallyChecked declared gives state " + num(s->partState()) + ", checked "
            + num(s->partChecked()));
    s.tap("#part");
    s.frames(3);
    EXPECT2(s->partState() == 2 && s->partChecked(),
            "a click on a partial box without tristate gives state " + num(s->partState()) + ", checked "
            + num(s->partChecked()) + "; want Checked");
    s.tap("#cdl");
    s.frames(3);
    EXPECT2(s->cdlState() == 1, "a tristate CheckDelegate's first click gives state " + num(s->cdlState()));
}

// A Keys.on<Key>Pressed handler starts accepted: a control that leaves a key
// alone must say so, or what holds it never hears the key.
DIL_TEST(ControlsPass19Fixes, keys_a_control_leaves_alone_pass_on)
{
    Screen<Fix> s(opts());
    s.frames(10);
    s.call(&Fix::fn_hsFocus);
    s.key(dil::keys::Key_Up);
    s.frames(2);
    EXPECT2(s->caught() == 1, "Up on a horizontal Slider reached its parent " + num(s->caught()) + " times");
    s.call(&Fix::fn_sblFocus);
    s.key(dil::keys::Key_Up);
    s.frames(2);
    EXPECT2(s->caught() == 2, "Up on a SpinBox at its top reached its parent (count " + num(s->caught()) + ")");
    s.call(&Fix::fn_cbFocus);
    s.key(dil::keys::Key_Escape);
    s.frames(2);
    EXPECT2(s->caught() == 12, "Escape on a closed ComboBox reached its parent (count " + num(s->caught()) + ")");
}

// Home and End jump; Right on the submenu's row opens it with its first row
// highlighted; Left there brings the menu back with the row highlighted.
DIL_TEST(ControlsPass19Fixes, menu_keys)
{
    Screen<Menu> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Menu::fn_openMenu);
    EXPECT2(s->menuOpen(), "the menu opened");
    s.key(dil::keys::Key_End);
    s.frames(2);
    EXPECT2(s->menuIndex() == 3, "End highlights row " + num(s->menuIndex()) + "; want 3 (Last)");
    s.key(dil::keys::Key_Home);
    s.frames(2);
    EXPECT2(s->menuIndex() == 0, "Home highlights row " + num(s->menuIndex()) + "; want 0");
    s.key(dil::keys::Key_Down);
    s.key(dil::keys::Key_Down);
    s.frames(2);
    EXPECT2(s->menuIndex() == 2, "two Downs reach the submenu row (" + num(s->menuIndex()) + ")");
    s.key(dil::keys::Key_Right);
    s.frames(5);
    // A cascading (desktop) menu keeps itself open beside its submenu; one that
    // does not (a phone's) swaps the submenu into its place.
    if (s->menuCascade())
        EXPECT2(s->subOpen() && s->menuOpen(), "Right opened the submenu beside the menu (cascade)");
    else
        EXPECT2(s->subOpen() && !s->menuOpen(), "Right opened the submenu in the menu's place");
    EXPECT2(s->subIndex() == 0, "...on its first row (" + num(s->subIndex()) + ")");
    s.key(dil::keys::Key_Left);
    s.frames(5);
    EXPECT2(!s->subOpen() && s->menuOpen(), "Left closed the submenu, the menu open");
    EXPECT2(s->menuIndex() == 2, "...on the submenu's row (" + num(s->menuIndex()) + ")");
    s.key(dil::keys::Key_Left);
    s.frames(3);
    EXPECT2(s->menuOpen(), "Left in a top-level menu leaves it open");
}

// On Windows, WinLayout: the affirmative button first.
DIL_TEST(ControlsPass19Fixes, dialog_buttons_in_platform_order)
{
    Screen<Menu> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Menu::fn_openDialog);
    s.call(&Menu::fn_readOrder);
    // The footer's buttons, left to right: what the Dialog lays out.
    EXPECT2(s->dlgFirst() == 0x400 && s->dlgSecond() == 0x400000,
            "the right-hand buttons are " + num(s->dlgFirst()) + ", " + num(s->dlgSecond())
            + "; want Ok (1024) then Cancel (4194304)");
    EXPECT2(s->dlgAcceptFirst(), "acceptText's button comes first on Windows too");
}

#if DIL_ACCESSIBILITY
static const dil::a11y::Node* node_of(const std::vector<dil::a11y::Node>& v, const dil::Item* it)
{
    for (const dil::a11y::Node& n : v)
        if (n.item == it)
            return &n;
    return nullptr;
}

// ProgressBar says a percentage; BusyIndicator is said while it runs.
DIL_TEST(ControlsPass19Fixes, indicators_speak)
{
    Screen<Fix> s(opts());
    s.frames(10);   // a running BusyIndicator never settles
    std::vector<dil::a11y::Node> v = dil::a11y::tree(s.root());
    const dil::a11y::Node* pb = node_of(v, s.find("#pb").item());
    EXPECT2(pb && pb->description == "42%", "ProgressBar 0.42 says \"" + (pb ? pb->description : "(no node)") + "\"");
    const dil::a11y::Node* busy = node_of(v, s.find("#busy").item());
    EXPECT2(busy && busy->role == dil::AccessibleRole::ProgressBar, "a running BusyIndicator is a ProgressBar node");
    s.call(&Fix::fn_busyStop);
    v = dil::a11y::tree(s.root());
    EXPECT2(!node_of(v, s.find("#busy").item()), "a stopped BusyIndicator is not in the tree");
}

// A slider is adjustable, not clickable, and an adjust steps it; a Tumbler
// steps to the next item, an editable SpinBox up one, the TimePicker's hour.
DIL_TEST(ControlsPass19Fixes, adjust_steps_sliders)
{
    Screen<Fix> s(opts());
    s.frames(10);   // a running BusyIndicator never settles
    std::vector<dil::a11y::Node> v = dil::a11y::tree(s.root());
    const dil::a11y::Node* sl = node_of(v, s.find("#sl").item());
    EXPECT2(sl && sl->adjustable && !sl->clickable, "a Slider node is adjustable and not clickable");
    auto adjust = [&](const char* sel, int dir) {
        const dil::Item* it = s.find(sel).item();
        bool took = false;
        s.call_with([&](Fix&, const dil::Ctx& c) { took = dil::a11y::adjust_item(c, s.root(), it, dir); });
        return took;
    };
    const bool took1 = adjust("#sl", 1);
    EXPECT2(took1 && fabs(s->slValue() - 6) < 0.001, "adjust +1 on a Slider at 5 gave " + num(s->slValue())
            + (took1 ? "" : " (no key taken)"));
    EXPECT2(adjust("#sl", -1) && fabs(s->slValue() - 5) < 0.001, "adjust -1 gave " + num(s->slValue()));
    EXPECT2(adjust("#tu", 1) && s->tuIndex() == 4, "adjust +1 on a Tumbler at 3 gave " + num(s->tuIndex()));
    EXPECT2(adjust("#sb", 1) && s->sbValue() == 51, "adjust +1 on an editable SpinBox at 50 gave " + num(s->sbValue()));
    EXPECT2(adjust("#tpk", 1) && s->tpkHour() == 8, "adjust +1 on a TimePicker at 7:30 gave hour " + num(s->tpkHour()));
}
#endif
