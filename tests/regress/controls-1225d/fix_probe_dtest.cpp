// Controls review 2026-12-25, fourth pass: what its fixes changed
// (fix-probe.dil).
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1225d -Dil fix-probe.dil -Cpp fix_probe_dtest.cpp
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

namespace f1225d {
using P = ui::Fix1225d;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool tried = false;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)   // tests/regress/controls-1225d/x.cpp -> the root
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

// Enter on a button in a dialog's content clicks that button; it went past
// it to the dialog's OK.
DIL_TEST(Fix1225d, enter_clicks_the_focused_button_in_a_dialog)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openForm);
    s.frames(20);
    s.call(&P::fn_focusBrowse);
    s.frames(2);
    s.key(K::Key_Return);
    s.frames(3);
    EXPECT_COMPARE(s->browses(), 1);
    EXPECT_COMPARE(s->accepts(), 0);
    EXPECT(s->formOpen());
}

// Escape with a field's suggestions up in a dialog shuts the suggestions,
// and only the next one the dialog.
DIL_TEST(Fix1225d, escape_shuts_the_suggestions_before_the_dialog)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openForm);
    s.frames(20);
    s.call(&P::fn_focusAc);
    s.frames(2);
    s.key('J', 0, "j");
    s.frames(20);
    EXPECT(s->listOpen());
    s.key(K::Key_Escape);
    s.frames(20);
    EXPECT(!s->listOpen());
    EXPECT(s->formOpen());
    s.key(K::Key_Escape);
    s.frames(20);
    EXPECT(!s->formOpen());
}

// A dialog that does not close on Escape counts it (dil_backs), for what it
// holds to go a step back: a DatePickerDialog's page of years.
DIL_TEST(Fix1225d, a_dialog_that_keeps_escape_says_so)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openHeld);
    s.frames(20);
    EXPECT_COMPARE(s->backs(), 0);
    s.key(K::Key_Escape);
    s.frames(3);
    EXPECT_COMPARE(s->backs(), 1);
    EXPECT(s->heldOpen());
}

// Escape on a pushed page is a Shortcut's first, and pops the page only
// when nothing wanted it.
DIL_TEST(Fix1225d, escape_is_the_pages_before_it_pops_it)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_pushSecond);
    s.frames(3);
    EXPECT_COMPARE(s->depth(), 2);
    s.call(&P::fn_arm);
    s.frames(2);
    s.key(K::Key_Escape);
    s.frames(3);
    EXPECT_COMPARE(s->escapes(), 1);
    EXPECT_COMPARE(s->depth(), 2);
    s.key(K::Key_Escape);
    s.frames(40);
    EXPECT_COMPARE(s->escapes(), 1);
    EXPECT_COMPARE(s->depth(), 1);
}

// A ComboBox with no rows opens nothing.
DIL_TEST(Fix1225d, an_empty_combo_box_does_not_open)
{
    S s(opts());
    s.frames(6);
    s.call(&P::fn_openNone);
    s.frames(6);
    EXPECT(!s->comboOpen());
}

// A BottomSheet says opened() once it has come to rest, not as it sets off.
DIL_TEST(Fix1225d, a_sheet_says_opened_when_it_is_up)
{
    S s(opts());
    s.frames(6);
    // (the first showing has no slide: the sheet learns its room as it is laid out)
    s.call(&P::fn_openSheet);
    s.frames(60);
    EXPECT_COMPARE(s->sheetOpens(), 1);
    s.call(&P::fn_closeSheet);
    s.frames(60);
    s.call(&P::fn_openSheet);
    s.frames(2);
    EXPECT_COMPARE(s->sheetOpens(), 1);
    s.frames(60);
    EXPECT_COMPARE(s->sheetOpens(), 2);
}

// A key that would leave the page of months moves nothing; a date typed
// with the separator its language ends it with is a date.
DIL_TEST(Fix1225d, the_months_keys_stay_on_the_page_and_a_trailing_dot_is_read)
{
    S s(opts());
    s.frames(6);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_monthDownFrom(c, 9); });
    s.frames(2);
    EXPECT_COMPARE(s->monthAt(), 9);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_monthUpFrom(c, 2); });
    s.frames(2);
    EXPECT_COMPARE(s->monthAt(), 2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_monthDownFrom(c, 5); });
    s.frames(2);
    EXPECT_COMPARE(s->monthAt(), 8);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_parse(c, "1999. 11. 22."); });
    s.frames(2);
    EXPECT(s->dateOk());
}

} // namespace f1225d
