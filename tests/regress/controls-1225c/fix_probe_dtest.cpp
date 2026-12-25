// Controls review 2026-12-25, third pass: what its fixes changed
// (fix-probe.dil).
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1225c -Dil fix-probe.dil -Cpp fix_probe_dtest.cpp
#include "fix-probe.dil.h"

#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
namespace K = dil::keys;

namespace f1225c {
using P = ui::Fix1225c;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool tried = false;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)   // tests/regress/controls-1225c/x.cpp -> the root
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

// Enter still held from what opened a dialog repeats into it and answers
// nothing; a press of its own accepts.
DIL_TEST(Fix1225c, a_repeating_enter_does_not_answer_a_dialog)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openAsk);
    s.frames(6);
    EXPECT(s->askOpen());
    dil::input::key(true, K::Key_Return, 0, nullptr, true, s.now(), s.session());
    s.frames(3);
    EXPECT(s->askOpen());
    EXPECT_COMPARE(s->accepts(), 0);
    s.key(K::Key_Return);
    s.frames(3);
    EXPECT_COMPARE(s->accepts(), 1);
    EXPECT(!s->askOpen());
}

// Space inside a word typed on a closed ComboBox is part of the word, and
// opens nothing.
DIL_TEST(Fix1225c, a_space_in_a_typed_word_does_not_open_a_combo)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_focusCombo);
    s.frames(2);
    s.key('N', 0, "n");
    s.key('E', 0, "e");
    s.key('W', 0, "w");
    s.key(K::Key_Space, 0, " ");
    s.key('Y', 0, "y");
    s.frames(3);
    EXPECT_COMPARE(s->comboIndex(), 2);
    EXPECT(!s->comboOpen());
}

// Page Up is ten steps on a SpinBox, End and Home its two ends.
DIL_TEST(Fix1225c, page_and_end_keys_step_a_spin_box)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_focusSpin);
    s.frames(2);
    s.key(K::Key_PageUp);
    s.frames(2);
    EXPECT_COMPARE(s->spinValue(), 60);
    s.key(K::Key_End);
    s.frames(2);
    EXPECT_COMPARE(s->spinValue(), 100);
    s.key(K::Key_Home);
    s.frames(2);
    EXPECT_COMPARE(s->spinValue(), 0);
}

// A Dial that wraps goes round under the keys too.
DIL_TEST(Fix1225c, the_keys_take_a_wrapping_dial_round)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_focusDial);
    s.frames(2);
    s.key(K::Key_Up);
    s.frames(2);
    EXPECT_COMPARE(s->dialValue(), 0.0);
    EXPECT_COMPARE(s->wraps(), 1);
}

// A mouse's press on a Dial turns it there and then; a finger's tap turns
// nothing.
DIL_TEST(Fix1225c, a_mouse_click_turns_a_dial_and_a_tap_does_not)
{
    S s(opts());
    s.frames(6);
    const dil::Rect r = s->plain().root().frame;
    const float     x = r.x + r.w * 0.5f, y = r.y + r.h * 0.08f;
    s.tap(x, y);
    s.frames(2);
    EXPECT_COMPARE(s->plainDial(), 0.0);
    s.mouse_drag(x, y, x, y, 1);
    s.frames(2);
    EXPECT_GT(s->plainDial(), 30.0);
}

// What begins with the text comes before what only holds it, and accents do
// not count.
DIL_TEST(Fix1225c, suggestions_rank_and_fold)
{
    S s(opts());
    s.frames(6);
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_typeAc(c, "an"); });
    s.frames(2);
    EXPECT_COMPARE(s->hits(), 3);
    EXPECT_COMPARE(s->firstHit(), std::string("Andorra"));
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_typeAc(c, "sao"); });
    s.frames(2);
    EXPECT_COMPARE(s->hits(), 1);
    EXPECT_COMPARE(s->firstHit(), std::string("S\xC3\xA3o Paulo"));
}

// A typed date takes another separator than the pattern's, and a year of two
// digits is the nearest one.
DIL_TEST(Fix1225c, a_typed_date_is_read_kindly)
{
    S s(opts());
    s.frames(6);
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_parse(c, "22-11-1999"); });
    EXPECT(s->dateOk());
    EXPECT_COMPARE(s->yearRead(), 1999);
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_parse(c, "1/2/85"); });
    EXPECT_COMPARE(s->yearRead(), 1985);
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_parse(c, "1/2/30"); });
    EXPECT_COMPARE(s->yearRead(), 2030);
    s.call_with([](P& x, const dil::Ctx& c) { x.fn_parse(c, "31/02/2026"); });
    EXPECT(!s->dateOk());
}

// A year picked goes on to its months, and a month picked back to the days.
DIL_TEST(Fix1225c, a_year_goes_on_to_its_months)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_pickYear);
    s.frames(3);
    EXPECT(s->monthsUp());
    s.call(&P::fn_pickMonth);
    s.frames(3);
    EXPECT(!s->monthsUp());
    EXPECT_COMPARE(s->shownMonth(), 2);
}

// A TimePickerDialog opens, and a rejected one puts its time back.
DIL_TEST(Fix1225c, a_time_picker_dialog_puts_back_what_was_rejected)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openTime);
    s.frames(6);
    EXPECT(s->timeOpen());
    s.call(&P::fn_rejectTime);
    s.frames(6);
    EXPECT(!s->timeOpen());
    EXPECT_COMPARE(s->timeHour(), 7);
}

// A long tip stays longer than a word; a word keeps the tip's own timeout.
DIL_TEST(Fix1225c, a_long_tip_stays_to_be_read)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_measureTips);
    s.frames(2);
    EXPECT_COMPARE(s->shortLife(), 3000.0);
    EXPECT_GT(s->longLife(), 3000.0);
    EXPECT_LT(s->longLife(), 9000.5);
}

// One of a set in a menu is marked as a radio button, the other rows as
// check boxes.
DIL_TEST(Fix1225c, an_exclusive_menu_row_is_a_radio)
{
    S s(opts());
    s.frames(6);
    EXPECT(s->radioRow());
    EXPECT(!s->checkRow());
}

} // namespace f1225c
