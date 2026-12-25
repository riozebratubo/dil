// Controls review 2026-11-23d.
// Two checks failed before the fixes (menu_rows_go_while_highlighted: a Menu
// kept currentIndex on a row that was gone; pager_shrinks_while_pressed: the
// release made a page past the new end current). The rest guard controls
// destroyed while active and children going while in use, which held.
//
//   .\tests\controls-core\review-1123d-dtest.ps1
#include "review-1123d-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_popup.h"

#include <stdio.h>
#include <string>
#include <vector>

using dil::test::Screen;
namespace K = dil::keys;
using M = dil::PointerDevice;
namespace life {
using P = ui::Review1123dLife;
using S = Screen<P>;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1000.0f;
    o.height = 760.0f;
    o.scale  = 1.0f;
    return o;
}

// After the control went: nothing left up, the keys do no harm, and a tap
// reaches the screen.
void after_gone(S& s, const char* what)
{
    s.frames(5);
    s.advance(500);
    const bool up = dil::popup_any_open();
    const dil::Rect tf = dil::popup_top_frame();
    printf("%s: popup still open %d (top %.0f,%.0f %.0fx%.0f)\n", what, (int)up, tf.x, tf.y, tf.w, tf.h);
    VERIFY(!up);
    s.key(K::Key_Tab);
    s.key(K::Key_Escape);
    s.key(K::Key_Down);
    s.key(K::Key_Return);
    s.frames(3);
    const int before = s->taps();
    s.tap("#after");
    s.frames(3);
    printf("%s: tap reached the screen %d\n", what, (int)(s->taps() == before + 1));
    COMPARE(s->taps(), before + 1);
}

dil::Rect rect_of(S& s, const char* sel) { return s.find(sel).rect(); }

DIL_TEST(Ctl1123d, combo_open)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    printf("before: %d\n", (int)dil::popup_any_open());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openCombo(c); });
    { const dil::Rect tf = dil::popup_top_frame(); printf("combo open at %.0f,%.0f %.0fx%.0f\n", tf.x, tf.y, tf.w, tf.h); }
    VERIFY(dil::popup_any_open());
    s->set_showCombo(false);
    after_gone(s, "combo");
}

DIL_TEST(Ctl1123d, menu_and_submenu_open)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openMenu(c); });
    VERIFY(dil::popup_any_open());
    s.key(K::Key_Down);
    s.key(K::Key_Down);
    s.key(K::Key_Right);
    s.frames(5);
    { const dil::Rect tf = dil::popup_top_frame(); printf("submenu at %.0f,%.0f %.0fx%.0f\n", tf.x, tf.y, tf.w, tf.h); }
    VERIFY(dil::popup_any_open());
    s->set_showMenu(false);
    after_gone(s, "menu");
}

DIL_TEST(Ctl1123d, dialog_open)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    VERIFY(dil::popup_any_open());
    s->set_showDialog(false);
    after_gone(s, "dialog");
}

DIL_TEST(Ctl1123d, dialog_with_open_combo)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDlgCombo(c); });
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openCombo2(c); });
    VERIFY(dil::popup_any_open());
    s->set_showDlgCombo(false);
    after_gone(s, "dialog+combo");
}

DIL_TEST(Ctl1123d, drawer_open)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDrawer(c); });
    s.frames(3);   // still sliding in
    s->set_showDrawer(false);
    after_gone(s, "drawer");
}

DIL_TEST(Ctl1123d, drawer_dragged_open)
{
    S s(opts());
    s.frames(2);
    s.press(0, 2.0f, 380.0f, M::Touch);
    for (int i = 1; i <= 6; ++i)
        s.move(0, 2.0f + 20.0f * (float)i, 380.0f, M::Touch);
    s->set_showDrawer(false);
    s.frames(2);
    s.move(0, 160.0f, 380.0f, M::Touch);
    s.release(0, 160.0f, 380.0f, M::Touch);
    after_gone(s, "drawer drag");
}

DIL_TEST(Ctl1123d, popup_open)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openPopup(c); });
    VERIFY(dil::popup_any_open());
    s->set_showPopup(false);
    after_gone(s, "popup");
}

DIL_TEST(Ctl1123d, tooltip_shown)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    const dil::Rect r = rect_of(s, "text:'Tip'");
    s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.advance(300);
    printf("tip up %d\n", (int)dil::popup_any_open());
    VERIFY(dil::popup_any_open());
    s->set_showTip(false);
    after_gone(s, "tooltip");
}

DIL_TEST(Ctl1123d, palette_open)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openPalette(c); });
    VERIFY(dil::popup_any_open());
    s->set_showPalette(false);
    after_gone(s, "palette");
}

DIL_TEST(Ctl1123d, delay_button_held)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    const dil::Rect r = rect_of(s, "DelayButton");
    const float x = r.x + r.w * 0.5f, y = r.y + r.h * 0.5f;
    s.press(0, x, y, M::Mouse);
    s.advance(150);
    s->set_showDelay(false);
    s.advance(600);
    s.release(0, x, y, M::Mouse);
    printf("activated %d\n", s->activated());
    COMPARE(s->activated(), 0);
    after_gone(s, "delay");
}

DIL_TEST(Ctl1123d, spin_held)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    const dil::Rect r = rect_of(s, "SpinBox");
    const float x = r.x + r.w - 12.0f, y = r.y + r.h * 0.5f;
    s.press(0, x, y, M::Mouse);
    s.advance(900);
    const int v = s->spinValue();
    printf("spin while held %d\n", v);
    s->set_showSpin(false);
    s.advance(900);
    s.release(0, x, y, M::Mouse);
    after_gone(s, "spin");
}

DIL_TEST(Ctl1123d, slider_dragged)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    const dil::Rect r = rect_of(s, "Slider");
    const float y = r.y + r.h * 0.5f;
    s.press(0, r.x + 20.0f, y, M::Mouse);
    s.move(0, r.x + 80.0f, y, M::Mouse);
    s->set_showSlider(false);
    s.frames(2);
    s.move(0, r.x + 120.0f, y, M::Mouse);
    s.release(0, r.x + 120.0f, y, M::Mouse);
    after_gone(s, "slider");
}

DIL_TEST(Ctl1123d, swipe_dragged)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    const dil::Rect r = rect_of(s, "SwipeView");
    const float y = r.y + r.h * 0.5f;
    s.press(0, r.x + 250.0f, y, M::Touch);
    for (int i = 1; i <= 5; ++i)
        s.move(0, r.x + 250.0f - 25.0f * (float)i, y, M::Touch);
    s->set_showSwipe(false);
    s.frames(2);
    s.move(0, r.x + 50.0f, y, M::Touch);
    s.release(0, r.x + 50.0f, y, M::Touch);
    after_gone(s, "swipe");
}

DIL_TEST(Ctl1123d, swipe_settling)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    const dil::Rect r = rect_of(s, "SwipeView");
    const float y = r.y + r.h * 0.5f;
    s.press(0, r.x + 250.0f, y, M::Touch);
    for (int i = 1; i <= 5; ++i)
        s.move(0, r.x + 250.0f - 30.0f * (float)i, y, M::Touch);
    s.release(0, r.x + 100.0f, y, M::Touch);
    s.frames(2);   // snapping to the next page
    s->set_showSwipe(false);
    after_gone(s, "swipe settling");
}

DIL_TEST(Ctl1123d, split_dragged)
{
    S s(opts());
    s->set_showDrawer(false);
    s.frames(2);
    const dil::Rect r = rect_of(s, "SplitView");
    const float y = r.y + r.h * 0.5f;
    // The handle is just past the first pane's 150.
    float hx = r.x + 151.0f;
    s.press(0, hx, y, M::Mouse);
    s.move(0, hx + 20.0f, y, M::Mouse);
    s->set_showSplit(false);
    s.frames(2);
    s.move(0, hx + 40.0f, y, M::Mouse);
    s.release(0, hx + 40.0f, y, M::Mouse);
    after_gone(s, "split");
}


} // namespace life

namespace shrink {
using P = ui::Review1123dShrink;
using S = Screen<P>;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1000.0f;
    o.height = 760.0f;
    o.scale  = 1.0f;
    return o;
}

void tap_after(S& s, const char* what)
{
    s.frames(3);
    const int before = s->taps();
    s.tap("Button{text='After'}");
    s.frames(3);
    printf("%s: tap reached the screen %d\n", what, (int)(s->taps() == before + 1));
    COMPARE(s->taps(), before + 1);
}

DIL_TEST(Ctl1123d, menu_rows_go_while_highlighted)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openMenu(c); });
    for (int i = 0; i < 5; ++i)
        s.key(K::Key_Down);
    printf("menu index before %d\n", s->menuIndex());
    s->set_menuRows({ "A" });
    s.frames(3);
    printf("menu index after %d (open %d)\n", s->menuIndex(), (int)s->menuOpen());
    COMPARE(s->menuIndex(), -1);
    s.key(K::Key_Return);
    s.frames(3);
    printf("Return on the gone row: picked '%s', open %d, index %d\n", s->menuPicked().c_str(), (int)s->menuOpen(), s->menuIndex());
    if (!s->menuOpen())
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_openMenu(c); });
    s.key(K::Key_Down);
    printf("Down: index %d\n", s->menuIndex());
    s.key(K::Key_Return);
    s.frames(3);
    printf("picked '%s'\n", s->menuPicked().c_str());
    COMPARE(s->menuPicked(), std::string("A"));
    tap_after(s, "menu");
}

DIL_TEST(Ctl1123d, tabs_go_while_current)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_lastTab(c); });
    printf("bar %d / %d\n", s->barIndex(), s->barCount());
    s->set_nTabs(2);
    s.frames(4);
    printf("bar after %d / %d\n", s->barIndex(), s->barCount());
    COMPARE(s->barCount(), 2);
    COMPARE(s->barIndex(), 1);
    s.key(K::Key_Left);
    s.key(K::Key_Right);
    s.key(K::Key_Space);
    s.frames(3);
    printf("bar after keys %d\n", s->barIndex());
    s->set_nTabs(0);
    s.frames(3);
    printf("bar emptied %d / %d\n", s->barIndex(), s->barCount());
    COMPARE(s->barIndex(), -1);
    s->set_nTabs(3);
    s.frames(3);
    printf("bar refilled %d / %d\n", s->barIndex(), s->barCount());
    COMPARE(s->barIndex(), 0);
    tap_after(s, "tabs");
}

DIL_TEST(Ctl1123d, pages_go_while_shown)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_lastPage(c); });
    s.advance(600);
    printf("swipe %d / %d\n", s->swipeIndex(), s->swipeCount());
    s->set_nPages(2);
    s.frames(3);
    s.advance(600);
    printf("swipe after %d / %d\n", s->swipeIndex(), s->swipeCount());
    COMPARE(s->swipeCount(), 2);
    COMPARE(s->swipeIndex(), 1);
    // The page shown is page 1, not a gap.
    const dil::Rect r = s.find("SwipeView").rect();
    const dil::test::Bitmap b = s.grab();
    const size_t o = ((size_t)(r.y + r.h * 0.5f) * (size_t)b.w + (size_t)(r.x + r.w * 0.5f)) * 4;
    printf("centre pixel %d %d %d\n", b.rgba[o], b.rgba[o + 1], b.rgba[o + 2]);
    VERIFY(b.rgba[o] < 60 && b.rgba[o + 2] > 200);   // page 1 is blue
    tap_after(s, "pages");
}

DIL_TEST(Ctl1123d, pages_go_mid_drag)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_lastPage(c); });
    s.advance(600);
    const dil::Rect r = s.find("SwipeView").rect();
    const float y = r.y + r.h * 0.5f;
    s.press(0, r.x + 60.0f, y, M::Touch);
    for (int i = 1; i <= 5; ++i)
        s.move(0, r.x + 60.0f + 30.0f * (float)i, y, M::Touch);
    s->set_nPages(1);
    s.frames(2);
    s.move(0, r.x + 240.0f, y, M::Touch);
    s.release(0, r.x + 240.0f, y, M::Touch);
    s.advance(800);
    printf("swipe after drag %d / %d\n", s->swipeIndex(), s->swipeCount());
    COMPARE(s->swipeIndex(), 0);
    tap_after(s, "pages drag");
}

DIL_TEST(Ctl1123d, pane_goes_while_dragged)
{
    S s(opts());
    s.frames(2);
    dil::Item* sv = s.find("SplitView").item();
    const dil::Rect r = s.find("SplitView").rect();
    float hx = -1.0f;
    if (const std::vector<dil::Item*>* k = sv->child_list())
    {
        int n = 0;
        for (dil::Item* it : *k)
        {
            printf("  child %d: x %.0f w %.0f\n", n++, it->frame.x, it->frame.w);
        }
    }
    // The second handle: between the 2nd and 3rd panes, about 120 + 120 in.
    hx = r.x + 245.0f;
    const float y = r.y + r.h * 0.5f;
    s.press(0, hx, y, M::Mouse);
    s.move(0, hx + 15.0f, y, M::Mouse);
    s->set_thirdPane(false);
    s.frames(2);
    s.move(0, hx + 40.0f, y, M::Mouse);
    s.move(0, hx - 40.0f, y, M::Mouse);
    s.release(0, hx - 40.0f, y, M::Mouse);
    s.frames(3);
    if (const std::vector<dil::Item*>* k = sv->child_list())
    {
        int n = 0;
        for (dil::Item* it : *k)
            printf("  after %d: x %.0f w %.0f vis %d\n", n++, it->frame.x, it->frame.w, (int)it->visible);
    }
    s->set_thirdPane(true);
    s.frames(3);
    tap_after(s, "split");
}

DIL_TEST(Ctl1123d, toolbar_row_goes_while_dragged)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_editTools(c); });
    const dil::Rect r = s.find("EditableToolBarModel").rect();
    const float y = r.y + r.h * 0.5f;
    // Find the last piece: walk right to left until something is under the pointer.
    const float x0 = r.x + 200.0f;
    s.press(0, x0, y, M::Mouse);
    for (int i = 1; i <= 6; ++i)
        s.move(0, x0 - 20.0f * (float)i, y, M::Mouse);
    s->set_barRows({ ui::EditableToolBarItem{ "a", "Alpha" }, ui::EditableToolBarItem{ "b", "Beta" } });
    s.frames(3);
    for (int i = 1; i <= 6; ++i)
        s.move(0, x0 - 120.0f + 30.0f * (float)i, y, M::Mouse);
    s.release(0, x0 + 60.0f, y, M::Mouse);
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_saveTools(c); });
    printf("keys %d, saved %d\n", s->toolKeys(), (int)s->savedOrder().size());
    for (const std::string& k : s->savedOrder())
        printf("  saved %s\n", k.c_str());
    VERIFY(s->toolKeys() == 2);
    tap_after(s, "toolbar");
}

DIL_TEST(Ctl1123d, radios_go_while_checked)
{
    S s(opts());
    s.frames(2);
    s.tap("text:'R3'");
    s.frames(2);
    printf("radio %d\n", s->radioPicked());
    COMPARE(s->radioPicked(), 3);
    { bool h = false; s.call_with([&](P& p, const dil::Ctx& c) { h = p.fn_grpHas(c); }); VERIFY(h); }
    s->set_nRadios(2);
    s.frames(3);
    bool gh = true; s.call_with([&](P& p, const dil::Ctx& c) { gh = p.fn_grpHas(c); }); printf("group after the checked one went: has %d, state %d\n", (int)gh, s->grpState());
    VERIFY(!gh);
    COMPARE(s->grpState(), 0);
    s.key(K::Key_Up);
    s.key(K::Key_Down);
    s.key(K::Key_Space);
    s.key(K::Key_Tab);
    s.frames(2);
    s->set_nRadios(4);
    s.frames(3);
    s.tap("text:'R1'");
    s.frames(2);
    COMPARE(s->radioPicked(), 1);
    tap_after(s, "radios");
}

DIL_TEST(Ctl1123d, combo_rows_go_while_highlighted)
{
    S s(opts());
    s.frames(2);
    s.tap("ComboBox");
    s.frames(3);
    for (int i = 0; i < 5; ++i)
        s.key(K::Key_Down);
    printf("combo hi before %d\n", s->comboHi());
    s->set_comboRows({ "One", "Two" });
    s.frames(3);
    printf("combo hi after %d\n", s->comboHi());
    s.key(K::Key_Return);
    s.frames(3);
    printf("combo %d '%s'\n", s->comboIndex(), s->comboText().c_str());
    VERIFY(s->comboIndex() >= 0 && s->comboIndex() < 2);
    tap_after(s, "combo");
}

DIL_TEST(Ctl1123d, combo_current_past_new_end)
{
    S s(opts());
    s.frames(2);
    s.tap("ComboBox");
    s.frames(3);
    for (int i = 0; i < 5; ++i)
        s.key(K::Key_Down);
    s.key(K::Key_Return);
    s.frames(3);
    printf("combo picked %d '%s'\n", s->comboIndex(), s->comboText().c_str());
    s->set_comboRows({ "One", "Two" });
    s.frames(3);
    printf("combo after shrink %d '%s'\n", s->comboIndex(), s->comboText().c_str());
    VERIFY(s->comboIndex() < 2);
}

namespace {

// The Texts under `it` that say exactly `words` (an open list's rows are in
// its popup's tree, which a selector does not walk), and the first of them.
void texts_saying(dil::Item* it, const std::string& words, std::vector<dil::Item*>& out)
{
    if (!it || !it->visible)
        return;
    if (dynamic_cast<dil::Text*>(it) && dil::test::Found(it, words).text() == words)
        out.push_back(it);
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (dil::Item* k : *kids)
            texts_saying(k, words, out);
}

int rows_saying(dil::Item* list, const std::string& words)
{
    std::vector<dil::Item*> found;
    texts_saying(list, words, found);
    return (int)found.size();
}

bool tap_row(S& s, dil::Item* list, const std::string& words)
{
    std::vector<dil::Item*> found;
    texts_saying(list, words, found);
    if (found.empty())
        return false;
    const dil::Rect r = dil::test::Found(found[0], words).rect();
    s.tap(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.frames(3);
    return true;
}

}   // namespace

// A long list makes a window of its rows, not all of them, and the window
// goes with the scroll: the last row is there to be tapped once the keys have
// gone to it (controls review 2026-12-24).
DIL_TEST(Ctl1123d, combo_long_list_makes_the_rows_in_sight)
{
    S s(opts());
    s.frames(2);
    std::vector<std::string> rows;
    for (int i = 0; i < 500; ++i)
        rows.push_back("Row " + std::to_string(i));
    s->set_comboRows(rows);
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openCombo(c); });
    s.frames(3);
    s.advance(400);
    dil::Item* const list = dil::popup_for(&s->combo()).content;
    VERIFY(list != nullptr);
    // Far fewer rows than values: the first are there, one far down is not.
    COMPARE(rows_saying(list, "Row 1"), 1);
    COMPARE(rows_saying(list, "Row 300"), 0);
    // To the last row, as End takes the highlight there.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_comboTo(c, 499); });
    s.frames(3);
    s.advance(400);
    COMPARE(rows_saying(list, "Row 1"), 0);
    VERIFY(tap_row(s, list, "Row 499"));
    COMPARE(s->comboIndex(), 499);
    COMPARE(s->comboText(), std::string("Row 499"));
    // Back near the top with the keys, a row there.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openCombo(c); });
    s.frames(3);
    s.advance(400);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_comboTo(c, 3); });
    s.frames(3);
    s.advance(400);
    // (row 3 is at the list's top now; the one under it is in sight)
    VERIFY(tap_row(s, list, "Row 4"));
    COMPARE(s->comboIndex(), 4);
}

// The same with a `delegate:` of the screen's own: its elements run over the
// window too, each showing the row it stands for, and a tap picks that row.
DIL_TEST(Ctl1123d, combo_long_list_with_a_delegate)
{
    S s(opts());
    s.frames(2);
    std::vector<std::string> rows;
    for (int i = 0; i < 400; ++i)
        rows.push_back("Item " + std::to_string(i));
    s->set_longRows(rows);
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openLong(c); });
    s.frames(3);
    s.advance(400);
    dil::Item* const list = dil::popup_for(&s->longCombo()).content;
    VERIFY(list != nullptr);
    COMPARE(s->longMade(), 100);
    COMPARE(rows_saying(list, "d Item 1"), 1);
    COMPARE(rows_saying(list, "d Item 300"), 0);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_longTo(c, 399); });
    s.frames(3);
    s.advance(400);
    COMPARE(rows_saying(list, "d Item 1"), 0);
    VERIFY(tap_row(s, list, "d Item 399"));
    COMPARE(s->longIndex(), 399);
    COMPARE(s->longText(), std::string("Item 399"));
    // A short list after a long one: every row, from the first.
    s->set_longRows({ "a", "b", "c" });
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openLong(c); });
    s.frames(3);
    s.advance(400);
    COMPARE(s->longMade(), 3);
    VERIFY(tap_row(s, list, "d b"));
    COMPARE(s->longIndex(), 1);
}

DIL_TEST(Ctl1123d, tumbler_values_shrink)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_tumblerLast(c); });
    s.advance(600);
    printf("tumbler %d '%s'\n", s->tumblerIndex(), s->tumblerText().c_str());
    s->set_tumblerRows({ "0", "1", "2" });
    s.frames(3);
    s.advance(600);
    printf("tumbler after %d '%s'\n", s->tumblerIndex(), s->tumblerText().c_str());
    COMPARE(s->tumblerIndex(), 2);
    COMPARE(s->tumblerText(), std::string("2"));
    // Grown again past the rows shown: it wraps again, still on "2".
    s->set_tumblerRows({ "0", "1", "2", "3", "4", "5", "6" });
    s.frames(3);
    s.advance(600);
    printf("tumbler regrown %d '%s'\n", s->tumblerIndex(), s->tumblerText().c_str());
    COMPARE(s->tumblerIndex(), 2);
}


} // namespace shrink

namespace change {
using P = ui::Review1123dChange;
using S = Screen<P>;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1000.0f;
    o.height = 760.0f;
    o.scale  = 1.0f;
    return o;
}

// `to` lowered under the held up button: the value comes down to it and the
// repeat goes no further.
DIL_TEST(Ctl1123d, spin_to_lowered_while_held)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("SpinBox").rect();
    const float x = r.x + r.w - 12.0f, y = r.y + r.h * 0.5f;
    s.press(0, x, y, M::Mouse);
    s.advance(700);
    printf("held: %d\n", s->spinNow());
    s->set_spinTo(97);
    s.advance(700);
    printf("to 97: %d\n", s->spinNow());
    COMPARE(s->spinNow(), 97);
    s.release(0, x, y, M::Mouse);
    s.frames(2);
    s->set_spinTo(50);
    s.frames(3);
    printf("to 50 at rest: %d\n", s->spinNow());
    COMPARE(s->spinNow(), 50);
}

// The range shrunk under a drag: the value stays inside it.
DIL_TEST(Ctl1123d, slider_to_lowered_mid_drag)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("Slider").rect();
    const float y = r.y + r.h * 0.5f;
    s.press(0, r.x + r.w * 0.5f, y, M::Mouse);
    s.move(0, r.x + r.w * 0.7f, y, M::Mouse);
    printf("dragged: %.2f\n", s->sliderValue());
    s->set_sliderTo(40);
    s.frames(2);
    printf("to 40 mid-drag: value %.2f position %.3f\n", s->sliderValue(), s->sliderPos());
    VERIFY(s->sliderValue() <= 40.0);
    s.move(0, r.x + r.w * 0.9f, y, M::Mouse);
    printf("moved on: value %.2f\n", s->sliderValue());
    VERIFY(s->sliderValue() <= 40.0);
    s.release(0, r.x + r.w * 0.9f, y, M::Mouse);
    s.frames(2);
    VERIFY(s->sliderPos() <= 1.0001);
}

DIL_TEST(Ctl1123d, range_to_lowered)
{
    S s(opts());
    s.frames(2);
    s->set_rangeTo(50);
    s.frames(3);
    printf("range 0..50: first %.2f second %.2f\n", s->rangeFirst(), s->rangeSecond());
    VERIFY(s->rangeSecond() <= 50.0);
    VERIFY(s->rangeFirst() <= s->rangeSecond());
    s->set_rangeTo(10);
    s.frames(3);
    printf("range 0..10: first %.2f second %.2f\n", s->rangeFirst(), s->rangeSecond());
    VERIFY(s->rangeSecond() <= 10.0);
    VERIFY(s->rangeFirst() <= s->rangeSecond());
}

// The button the keyboard is on goes: Return still does what the dialog's
// default does (or nothing), and nothing is left focused that is gone.
DIL_TEST(Ctl1123d, dialog_focused_button_goes)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.key(K::Key_Right);   // from the default button to the other one
    s.key(K::Key_Right);
    s.frames(2);
    s->set_dlgButtons(0x400);   // Ok only
    s.frames(3);
    s.key(K::Key_Tab);
    s.key(K::Key_Return);
    s.frames(3);
    printf("accepted %d rejected %d open %d\n", s->dlgAccepted(), s->dlgRejected(), (int)s->dlgOpen());
    COMPARE(s->dlgAccepted(), 1);
}

// Fewer pages while a dot is pressed: the release commits no page past the end.
DIL_TEST(Ctl1123d, pager_shrinks_while_pressed)
{
    S s(opts());
    s.frames(2);
    const dil::Rect r = s.find("PageIndicator").rect();
    const float y = r.y + r.h * 0.5f;
    const float x = r.x + r.w - 8.0f;   // the last dot
    s.press(0, x, y, M::Touch);
    printf("pressed %d\n", s->pagerPressed());
    s->set_pageCount(3);
    s.frames(2);
    printf("pressed after shrink %d\n", s->pagerPressed());
    s.release(0, x, y, M::Touch);
    s.frames(2);
    printf("current %d of 3\n", s->pageCurrent());
    VERIFY(s->pageCurrent() < 3);
}

DIL_TEST(Ctl1123d, dial_to_lowered)
{
    S s(opts());
    s.frames(2);
    s->set_dialTo(50);
    s.frames(3);
    printf("dial: %.2f\n", s->dialValue());
    VERIFY(s->dialValue() <= 50.0);
}

DIL_TEST(Ctl1123d, tumbler_rows_change)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_tumblerTo(c, 5); });
    s.advance(500);
    s->set_tumblerRows(3);
    s.frames(3);
    s.advance(500);
    printf("tumbler %d\n", s->tumblerIndex());
    COMPARE(s->tumblerIndex(), 5);
    s->set_tumblerRows(9);   // more than the values: a list, not a ring
    s.frames(3);
    s.advance(500);
    printf("tumbler, 9 rows of 7: %d\n", s->tumblerIndex());
    COMPARE(s->tumblerIndex(), 5);
}

} // namespace change
