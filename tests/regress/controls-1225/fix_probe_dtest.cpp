// Controls review 2026-12-25: what its fixes changed in how controls answer
// the keyboard and a finger (fix-probe.dil).
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1225 -Dil fix-probe.dil -Cpp fix_probe_dtest.cpp
#include "fix-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_encode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Screen;
namespace K = dil::keys;

namespace f1225 {
using P = ui::Fix1225;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool tried = false;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)   // tests/regress/controls-1225/x.cpp -> the root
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

// Left and Right go from tab to tab, and from one navigation item to the next.
DIL_TEST(Fix1225, arrows_walk_tabs_and_navigation_items)
{
    S s(opts());
    s.frames(5);
    s.call(&P::fn_focusTab);
    s.frames(2);
    s.key(K::Key_Right);
    s.frames(3);
    EXPECT_COMPARE(s->tabIndex(), 1);
    s.key(K::Key_Right);
    s.frames(3);
    EXPECT_COMPARE(s->tabIndex(), 2);
    s.key(K::Key_Left);
    s.frames(3);
    EXPECT_COMPARE(s->tabIndex(), 1);

    s.call(&P::fn_focusNav);
    s.frames(2);
    s.key(K::Key_Right);
    s.frames(3);
    EXPECT_COMPARE(s->navIndex(), 1);
    s.key(K::Key_Left);
    s.frames(3);
    EXPECT_COMPARE(s->navIndex(), 0);
}

// 0..0.3 by 0.1 is four marks and 0..0.7 eight: the division comes out a hair
// under the whole number.
DIL_TEST(Fix1225, step_marks_are_counted_whole)
{
    S s(opts());
    s.frames(5);
    EXPECT_COMPARE(s->ticks(), 4);
    EXPECT_COMPARE(s->rangeTicks(), 8);
}

// A modal sheet has the keyboard: Space does not press the button under it.
DIL_TEST(Fix1225, modal_sheet_takes_the_keys)
{
    S s(opts());
    s.frames(5);
    s.call(&P::fn_focusUnder);
    s.frames(2);
    s.call(&P::fn_openSheet);
    s.advance(600);
    EXPECT(s->sheetOpen());
    s.key(K::Key_Space);
    s.frames(3);
    EXPECT(!s->underClicked());
    s.key(K::Key_Escape);
    s.advance(600);
    EXPECT(!s->sheetOpen());
    // ...and the page has them again once it is shut.
    s.key(K::Key_Space);
    s.frames(3);
    EXPECT(s->underClicked());
}

// What is typed within a second is one word: "ste" is Steel, not a row under E.
DIL_TEST(Fix1225, combo_key_search_takes_a_word)
{
    S s(opts());
    s.frames(5);
    s.call(&P::fn_focusCombo);
    s.frames(2);
    s.key('S', 0, "s");
    s.frames(2);
    EXPECT_COMPARE(s->comboIndex(), 0);
    s.key('T', 0, "t");
    s.frames(2);
    EXPECT_COMPARE(s->comboIndex(), 0);
    s.key('E', 0, "e");
    s.frames(2);
    EXPECT_COMPARE(s->comboIndex(), 2);
    // After a second the next letter starts over; the same letter again walks on.
    s.advance(1200);
    s.key('S', 0, "s");
    s.frames(2);
    EXPECT_COMPARE(s->comboIndex(), 0);
    s.key('S', 0, "s");
    s.frames(2);
    EXPECT_COMPARE(s->comboIndex(), 1);
    // A shortcut is no search.
    s.advance(1200);
    s.key('T', K::ControlModifier, "t");
    s.frames(2);
    EXPECT_COMPARE(s->comboIndex(), 1);
}

DIL_TEST(Fix1225, tumbler_home_and_end)
{
    S s(opts());
    s.frames(5);
    s.call(&P::fn_focusTumbler);
    s.frames(2);
    s.key(K::Key_End);
    s.advance(600);
    EXPECT_COMPARE(s->tumblerIndex(), 2);
    s.key(K::Key_Home);
    s.advance(600);
    EXPECT_COMPARE(s->tumblerIndex(), 0);
}

DIL_TEST(Fix1225, time_spinner_boxes_hold_their_number)
{
    S s(opts());
    s.frames(5);
    EXPECT_GE(s->spinnerBox(), 140.0);
}

// Buttons wider together than the dialog go one under the other; a dialog
// with room keeps them in a row.
DIL_TEST(Fix1225, dialog_buttons_stack_when_too_wide)
{
    S s(opts());
    s.frames(5);
    s.call(&P::fn_openDialog);
    s.advance(600);
    EXPECT(s->dlgStacked());
    s.key(K::Key_Escape);
    s.advance(600);
    s.call(&P::fn_openWide);
    s.advance(600);
    EXPECT(!s->wideStacked());
}

// The button a menu was opened from has the keyboard again once it is shut.
DIL_TEST(Fix1225, menu_gives_the_keyboard_back)
{
    S s(opts());
    s.frames(5);
    s.call(&P::fn_focusMenuButton);
    s.frames(2);
    s.call(&P::fn_openMenu);
    s.advance(600);
    EXPECT(s->menuOpen());
    s.key(K::Key_Escape);
    s.advance(600);
    EXPECT(!s->menuOpen());
    s.key(K::Key_Space);
    s.frames(3);
    EXPECT_COMPARE(s->menuClicks(), 1);
}

// A press on a picker's strip picks nothing; letting go does.
DIL_TEST(Fix1225, picker_strip_waits_for_the_release)
{
    S s(opts());
    s.frames(5);
    s.press(1, 620.0f, 140.0f);
    s.frames(2);
    EXPECT_NEAR(s->hue(), 0.2, 0.001);
    s.release(1, 620.0f, 140.0f);
    s.frames(2);
    EXPECT_GT(s->hue(), 0.5);
}

DIL_TEST(Fix1225, segmented_choice_follows_fewer_options)
{
    S s(opts());
    s.frames(5);
    EXPECT_COMPARE(s->segment(), 2);
    s.call(&P::fn_fewerSegments);
    s.frames(3);
    EXPECT_COMPARE(s->segment(), 1);
}

// Eight tabs in 200 dp keep their least width and the row scrolls.
DIL_TEST(Fix1225, many_tabs_scroll)
{
    S s(opts());
    s.frames(5);
    EXPECT_GT(s->tabsWide(), s->tabsView() + 100.0);
}

// A tool: FIX_OUT=<dir> writes the page, the stacked dialog and the menu as
// pictures, to look at.
DIL_TEST(Fix1225, pictures)
{
    const char* out = getenv("FIX_OUT");
    if (!out)
        return;
    const char* names[] = { "page", "dialog", "menu", "sheet" };
    for (int k = 0; k < 4; ++k)
    {
        S s(opts());
        s.frames(5);
        if (k == 1) s.call(&P::fn_openDialog);
        if (k == 2) s.call(&P::fn_openMenu);
        if (k == 3) s.call(&P::fn_openSheet);
        s.advance(800);
        const dil::test::Bitmap g = s.grab();
        const std::vector<uint8_t> png = dil::encode_png(g.rgba.data(), g.w, g.h);
        char path[512];
        snprintf(path, sizeof path, "%s/fix-%s.png", out, names[k]);
        if (FILE* f = fopen(path, "wb")) { fwrite(png.data(), 1, png.size(), f); fclose(f); }
    }
}
} // namespace f1225
