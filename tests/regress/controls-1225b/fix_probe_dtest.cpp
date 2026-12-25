// Controls review 2026-12-25, second pass: what its fixes changed
// (fix-probe.dil).
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1225b -Dil fix-probe.dil -Cpp fix_probe_dtest.cpp
#include "fix-probe.dil.h"

#include "dil/runtime/dil_flick.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Screen;
namespace K = dil::keys;

namespace f1225b {
using P = ui::Fix1225b;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool tried = false;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)   // tests/regress/controls-1225b/x.cpp -> the root
            dir = dir.substr(0, dir.find_last_of("/\\"));
        if (dil::font::Face* f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str()))
            dil::font::set_default(f, 16.0f);
    }
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    return o;
}

// The first view under `it` that scrolls, of any kind.
static dil::Flickable* flick_in(dil::Item& it)
{
    if (dil::Flickable* f = it.as_flickable())
        return f;
    if (const std::vector<dil::Item*>* k = it.child_list())
        for (dil::Item* ch : *k)
            if (ch)
                if (dil::Flickable* f = flick_in(*ch))
                    return f;
    return nullptr;
}

// Eight tabs in 200 dp scroll, and each is as wide as its own label asks:
// the long one wider than the short one, none under the least width.
DIL_TEST(Fix1225b, scrolling_tabs_are_as_wide_as_their_labels)
{
    S s(opts());
    s.frames(6);
    EXPECT_GT(s->tabsWide(), s->tabsView() + 100.0);
    EXPECT_GE(s->shortTab(), 55.5);
    EXPECT_GT(s->longTab(), s->shortTab() + 40.0);
}

// Home and End go to the first and the last tab.
DIL_TEST(Fix1225b, home_and_end_walk_a_tab_bar)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_focusMany);
    s.frames(2);
    s.key(K::Key_End);
    s.frames(3);
    EXPECT_COMPARE(s->manyIndex(), 7);
    s.key(K::Key_Home);
    s.frames(3);
    EXPECT_COMPARE(s->manyIndex(), 0);
}

// A window's own header is not inside its body; a page's bars are, and add
// no inset of their own.
DIL_TEST(Fix1225b, bars_in_a_window_body_know_the_insets_are_kept)
{
    S s(opts());
    s.frames(6);
    DIL_EXPECT(!s->windowBarClear());
    DIL_EXPECT(s->pageBarClear());
    DIL_EXPECT(s->pageTabsClear());
}

// A Dial that is not live says `moved` as it is turned, and sets its value
// only as the finger lets go.
DIL_TEST(Fix1225b, a_dial_that_is_not_live_says_moved)
{
    S s(opts());
    s.frames(6);
    // The Dial is 0 at its bottom left: up the left side and over the top.
    const dil::Rect r = s->dial().root().frame;
    s.press(1, r.x + r.w * 0.05f, r.y + r.h * 0.5f);
    s.move(1, r.x + r.w * 0.2f, r.y + r.h * 0.2f);
    s.move(1, r.x + r.w * 0.5f, r.y + r.h * 0.05f);
    s.frames(2);
    EXPECT_GT(s->dialMoves(), 0);
    EXPECT_COMPARE(s->dialValue(), 0.0);
    s.release(1, r.x + r.w * 0.5f, r.y + r.h * 0.05f);
    s.frames(2);
    EXPECT_GT(s->dialValue(), 20.0);
}

// A SpinBox is as wide for 5 as for 12345: its range's ends say how wide.
DIL_TEST(Fix1225b, a_spin_box_keeps_its_width)
{
    S s(opts());
    s.frames(6);
    const double w = s->spinWidth();
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_spinTo(c, 12345); });
    s.frames(4);
    EXPECT_COMPARE(s->spinWidth(), w);
}

// Page Down in the open list moves the highlight a screenful.
DIL_TEST(Fix1225b, page_keys_walk_an_open_combo)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openCombo);
    s.frames(6);
    DIL_EXPECT(s->comboOpen());
    const int at = s->comboLit();
    s.key(K::Key_PageDown);
    s.frames(3);
    EXPECT_GT(s->comboLit(), at + 1);
    const int down = s->comboLit();
    s.key(K::Key_PageUp);
    s.frames(3);
    EXPECT_LT(s->comboLit(), down);
}

// A menu row asks for its shortcut's room.
DIL_TEST(Fix1225b, a_menu_row_keeps_room_for_its_shortcut)
{
    S s(opts());
    s.frames(6);
    EXPECT_GT(s->keyedRow(), s->plainRow() + 20.0);
}

// A sheet with a TabBar over its list follows the list, not the bar's row.
DIL_TEST(Fix1225b, a_sheet_follows_its_list_past_a_tab_bar)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openSheet);
    s.frames(40);
    DIL_EXPECT(s->sheetHasList());
    EXPECT_GT(s->sheetListTop(), 60.0);
}

// Lines that do not wrap run past the box, and the view scrolls to them:
// sideways as well as down, the caret brought into sight.
DIL_TEST(Fix1225b, lines_that_do_not_wrap_scroll_sideways)
{
    S s(opts());
    s.frames(6);
    DIL_EXPECT(s->noWrapWide());
    DIL_EXPECT(!s->wrapWide());
    dil::Flickable* f = flick_in(s->wide().root());
    DIL_EXPECT(f != nullptr);
    if (!f)
        return;
    EXPECT_GT(f->max_x(), 50.0f);
    EXPECT_COMPARE(f->content_x(), 0.0f);
    s.call(&P::fn_caretToEnd);
    s.frames(6);
    EXPECT_GT(f->content_x(), 50.0f);
    dil::Flickable* g = flick_in(s->wrapped().root());
    DIL_EXPECT(g != nullptr);
    if (g)
        EXPECT_LT(g->max_x(), 0.5f);
}

// Space held, and the focus taken away: the press is said over.
DIL_TEST(Fix1225b, a_held_space_is_let_go_with_the_focus)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_focusHold);
    s.frames(2);
    s.key_down(K::Key_Space);
    s.frames(2);
    EXPECT_COMPARE(s->holds(), 1);
    EXPECT_COMPARE(s->lets(), 0);
    s.call(&P::fn_focusOther);
    s.frames(3);
    EXPECT_COMPARE(s->lets(), 1);
}

// The wheel steps a RangeSlider's handle, and says moved.
DIL_TEST(Fix1225b, the_wheel_moves_a_range_slider)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_wheelRange);
    s.frames(3);
    EXPECT_COMPARE(s->rangeFirst(), 3.0);
    EXPECT_COMPARE(s->rangeMoves(), 1);
}

// A colour dialog with no buttons keeps the colour picked when it is shut
// by Escape.
DIL_TEST(Fix1225b, a_live_colour_dialog_keeps_its_pick)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openLive);
    s.frames(6);
    DIL_EXPECT(s->liveOpen());
    s.call(&P::fn_pickLive);
    s.frames(3);
    s.key(K::Key_Escape);
    s.frames(30);
    DIL_EXPECT(!s->liveOpen());
    EXPECT_COMPARE((int)(s->picked().u32() & 0xFFFFFFu), (int)(dil::Color::rgba(0x11, 0x22, 0x33, 0xff).u32() & 0xFFFFFFu));
}

// A long toast stays longer than a word.
DIL_TEST(Fix1225b, a_long_toast_stays_longer)
{
    S s(opts());
    s.frames(4);
    s.call(&P::fn_measureToasts);
    EXPECT_COMPARE(s->toastShort(), 2000);
    EXPECT_GT(s->toastLong(), 3000);
    EXPECT_LE(s->toastLong(), 4000);
}

} // namespace f1225b
