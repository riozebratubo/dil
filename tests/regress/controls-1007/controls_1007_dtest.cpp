// Controls review PASS 6 (2026-10-07): each check states the expected behaviour, so a
// FAIL is a finding confirmed. See controls-1007-probe.dil for the screen.
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1007 -Dil controls-1007-probe.dil -Cpp controls_1007_dtest.cpp
#include "controls-1007-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;
using Probe = ui::ControlsProbe1007;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string rs(const dil::Rect& r)
{
    return "(" + std::to_string(r.x) + "," + std::to_string(r.y) + " " + std::to_string(r.w) + "x" +
           std::to_string(r.h) + ")";
}

// The leftmost and rightmost edges the label under `it` reaches: its texts
// and pictures. (Its Rectangles counted too until 2026-12-09: the Material
// press ripple, a circle the button clips, came later and reached past it --
// the narrow-button case failed on that, not on the label. The CheckDelegate
// case below leaves its ink circle out the same way.)
void reach(const dil::Item* it, float& right, float& left)
{
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (const dil::Item* k : *kids)
        {
            if (!k || !k->visible)
                continue;
            const bool drawn = dynamic_cast<const dil::Text*>(k) || dynamic_cast<const dil::Image*>(k);
            if (drawn && k->frame.w > 0.0f && k->frame.h > 0.0f)
            {
                right = fmaxf(right, k->frame.x + k->frame.w);
                left  = fminf(left, k->frame.x);
            }
            reach(k, right, left);
        }
}

// Every visible descendant, for a failing check's message.
void dump(const dil::Item* it, std::string& out, int depth = 0)
{
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (const dil::Item* k : *kids)
        {
            if (!k || !k->visible)
                continue;
            const char* t = dynamic_cast<const dil::Text*>(k) ? "Text" : dynamic_cast<const dil::Rectangle*>(k) ? "Rect" : "Item";
            out += "\n" + std::string((size_t)depth * 2, ' ') + t + " " + rs(k->frame);
            dump(k, out, depth + 1);
        }
}

bool shown(const dil::Item* it)
{
    for (const dil::Item* p = it; p; p = p->parent)
        if (!p->visible)
            return false;
    return it && it->frame.w > 0.0f && it->frame.h > 0.0f;
}

} // namespace

// the Button: the content item is the box less the padding and IconLabel
// elides the text to it, so nothing is drawn past the button's edges.
DIL_TEST(ControlsPass6, narrow_button_label_stays_inside)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#nb").rect();
    float right = -1e9f, left = 1e9f;
    reach(s.find("#nb").item(), right, left);
    EXPECT2(right <= b.x + b.w + 0.5f && left >= b.x - 0.5f,
            "the label stays inside the button " + rs(b) + "; drawn from x " + std::to_string(left) +
                " to " + std::to_string(right) + [&] { std::string d; dump(s.find("#nb").item(), d); return d; }());
}

DIL_TEST(ControlsPass6, narrow_check_box_label_stays_inside)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect b = s.find("#ncb").rect();
    float right = -1e9f, left = 1e9f;
    reach(s.find("#ncb").item(), right, left);
    EXPECT2(right <= b.x + b.w + 0.5f,
            "the label stays inside the check box " + rs(b) + "; drawn to x " + std::to_string(right));
}

// GroupBox: `label:` replaces the title item and is shown whatever
// `title` is (a checkable group: label: CheckBox { text: ... }).
DIL_TEST(ControlsPass6, group_box_custom_label_shown)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(shown(s.find("#gbc").item()), "the label CheckBox is shown, at " + rs(s.find("#gbc").rect()));
}

// expected: a click sets `checked` from C++, which leaves a reference binding on it in
// place -- root.flag going true then false brings the box back to off.
DIL_TEST(ControlsPass6, check_box_binding_survives_a_tap)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#bcb");
    EXPECT2(s.settle(), "the tap settles");
    EXPECT2(s->bcbOn(), "the tap checked it");
    s.call(&Probe::fn_flagOn);
    EXPECT2(s.settle(), "flag on settles");
    s.call(&Probe::fn_flagOff);
    EXPECT2(s.settle(), "flag off settles");
    EXPECT2(!s->bcbOn(), "the box follows root.flag back to off");
}

// MenuItem is the button: unchecked by the app, the next pick checks it.
DIL_TEST(ControlsPass6, menu_item_unchecked_by_app_checks_on_next_pick)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_mmOpen);
    EXPECT2(s.settle(), "the menu opens");
    s.tap("#mi");
    EXPECT2(s.settle(), "the pick settles");
    EXPECT2(s->miOn(), "the first pick checked it");
    s.call(&Probe::fn_miOff);
    EXPECT2(s.settle(), "the app's uncheck settles");
    EXPECT2(!s->miOn(), "the app unchecked it");
    s.call(&Probe::fn_mmOpen);
    EXPECT2(s.settle(), "the menu opens again");
    s.tap("#mi");
    EXPECT2(s.settle(), "the second pick settles");
    EXPECT2(s->miOn(), "the second pick checked it again");
}

// ComboBox::setModel: a new model puts currentIndex at 0 (or -1 empty).
DIL_TEST(ControlsPass6, combo_box_new_model_resets_index)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_cmbTo2);
    EXPECT2(s.settle(), "the index settles");
    EXPECT_COMPARE((int)s->cmbIdx(), 2);
    s.call(&Probe::fn_citiesShort);
    EXPECT2(s.settle(), "the model settles");
    EXPECT2(s->cmbIdx() == 0 && std::string(s->cmbText()) == "Coimbra",
            "index 0, 'Coimbra' shown; got " + std::to_string((int)s->cmbIdx()) + " '" +
                std::string(s->cmbText()) + "'");
}

// the MenuBar takes Menus: each shows as an entry named by its title.
DIL_TEST(ControlsPass6, menu_bar_shows_menu_titles)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect bar = s.find("#mbar").rect();
    EXPECT2(bar.h > 0.0f, "the bar has a height, got " + rs(bar));
    EXPECT2(s.find("text:'File'").valid(), "an entry 'File' is on the bar");
}

// expected: a popup closing gives the focus back (the window's content item's focus
// scope keeps the field), so typing goes on into it.
DIL_TEST(ControlsPass6, menu_gives_focus_back_on_close)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_tfmFocusIt);
    s.frames(5);
    EXPECT2(s->tfmFocus(), "the field has focus");
    s.call(&Probe::fn_tfMenuOpen);
    s.frames(20);
    s.tap("#tfPaste");
    s.frames(20);
    EXPECT2(s->tfmFocus(), "the field has the focus back after the menu closed");
}

// SpinBox::setValue and Slider::setValue bound the value to the range.
DIL_TEST(ControlsPass6, out_of_range_values_are_bounded)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->spoVal(), 10);
    EXPECT2(s->sloVal() == 1.0, "the slider's value is 1, got " + std::to_string(s->sloVal()));
}

// CheckDelegate: the label is elided, the box stays inside the row.
DIL_TEST(ControlsPass6, narrow_check_delegate_keeps_its_box)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    // The text and the box (the 18-24 dp square); the Material ink circle
    // round the box reaches past the row, and is left out.
    const dil::Rect b = s.find("#ncd").rect();
    float right = -1e9f;
    std::vector<const dil::Item*> todo{ s.find("#ncd").item() };
    while (!todo.empty())
    {
        const dil::Item* it = todo.back();
        todo.pop_back();
        if (const std::vector<dil::Item*>* kids = it->child_list())
            for (const dil::Item* k : *kids)
            {
                if (!k || !k->visible)
                    continue;
                const bool box = dynamic_cast<const dil::Rectangle*>(k) && k->frame.w >= 16.0f &&
                                 k->frame.w <= 26.0f && k->frame.w == k->frame.h;
                if (dynamic_cast<const dil::Text*>(k) || box)
                    right = fmaxf(right, k->frame.x + k->frame.w);
                todo.push_back(k);
            }
    }
    EXPECT2(right <= b.x + b.w + 0.5f,
            "everything stays inside the row " + rs(b) + "; drawn to x " + std::to_string(right) +
                [&] { std::string d; dump(s.find("#ncd").item(), d); return d; }());
}

// ---- after the fixes: the APIs added ----------------------------------

// the editable ComboBox: Return on text that matches a row (ignoring case)
// makes it current, and says accepted.
DIL_TEST(ControlsPass6, editable_combo_box_accepts_a_typed_row)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT2(std::string(s->cmeEdit()) == "Lisbon", "editText starts as the current row's");
    const dil::Rect r = s.find("#cme").rect();
    s.tap(r.x + 30.0f, r.y + r.h * 0.5f);
    s.frames(10);
    s.key(dil::keys::Key_End);
    for (int i = 0; i < 6; ++i)
        s.key(dil::keys::Key_Backspace);
    s.type("porto");
    s.key(dil::keys::Key_Return);
    s.frames(10);
    EXPECT_COMPARE((int)s->cmeIdx(), 1);
    EXPECT_COMPARE((int)s->cmeAccepted(), 1);
}

DIL_TEST(ControlsPass6, page_footer_tab_bar_and_title)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    EXPECT_COMPARE((int)s->ftabPos(), 1);
    EXPECT2(std::string(s->pgfTitle()) == "Inbox", "Page.title reads back");
}

DIL_TEST(ControlsPass6, tool_tip_show_default_timeout_and_attached_show)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_tipSay);
    s.frames(5);
    EXPECT2(s->tipiUp() && std::string(s->tipiText()) == "Saved", "tip.show(\"Saved\") is up with its text");
    s.tap("#tipb");
    s.frames(5);
    EXPECT2(s->sharedUp() && std::string(s->sharedText()) == "Copied",
            "ToolTip.show(\"Copied\", 5000) shows the shared tip; up " + std::to_string(s->sharedUp()) +
                ", text '" + std::string(s->sharedText()) + "'");
}

DIL_TEST(ControlsPass6, text_area_append_slider_api_range_moves)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_tapLog);
    s.frames(5);
    EXPECT2(std::string(s->tapText()) == "one\ntwo", "append() adds paragraphs, got '" + std::string(s->tapText()) + "'");
    EXPECT2(s->slvVertical(), "orientation: Dil.Vertical makes it vertical");
    s.call(&Probe::fn_slvUp);
    s.frames(5);
    EXPECT2(fabs(s->slvVal() - 0.1) < 1e-6, "increase() steps by 0.1, got " + std::to_string(s->slvVal()));
    s.call(&Probe::fn_spoNarrow);
    s.frames(5);
    EXPECT_COMPARE((int)s->spoVal(), 5);
}

DIL_TEST(ControlsPass6, checkable_item_delegate)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#idc");
    EXPECT2(s.settle(), "the tap settles");
    EXPECT2(s->idcOn(), "a tap checks a checkable ItemDelegate");
}

namespace {

// Whether any Text under `it` was cut short when last laid out.
bool any_truncated(const dil::Item* it)
{
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (const dil::Item* k : *kids)
        {
            if (!k || !k->visible)
                continue;
            if (const dil::Text* t = dynamic_cast<const dil::Text*>(k))
                if (t->truncated())
                    return true;
            if (any_truncated(k))
                return true;
        }
    return false;
}

} // namespace

// A content-sized Button is as wide as its label: snapping its frame to the
// device pixels of a fractional density must not cut the label (seen in
// An app at 125 %: "Salv..."). The narrow one is still cut.
DIL_TEST(ControlsPass6, content_sized_buttons_never_cut_their_label)
{
    const float scales[] = { 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.625f, 3.0f };
    for (float k : scales)
    {
        dil::test::ScreenOptions o = opts();
        o.scale = k;
        Screen<Probe> s(o);
        EXPECT2(s.settle(), "the screen settles");
        for (const char* id : { "#cs1", "#cs2", "#cs3" })
            EXPECT2(!any_truncated(s.find(id).item()),
                    std::string(id) + " is not cut at scale " + std::to_string(k));
        EXPECT2(any_truncated(s.find("#nb").item()), "the narrow button is cut at scale " + std::to_string(k));
    }
}
