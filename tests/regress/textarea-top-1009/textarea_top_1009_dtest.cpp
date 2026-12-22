// TextArea opens at its top (2026-10-09). See textarea-top-1009.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir textarea-top-1009 -Dil textarea-top-1009.dil -Cpp textarea_top_1009_dtest.cpp
#include "textarea-top-1009.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::TextAreaTop1009;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

std::string num(double v) { return std::to_string(v); }

} // namespace

// Written, then focused, as an app's editor is opened.
DIL_TEST(TextAreaTop, written_then_focused_opens_at_top)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_open);
    s.settle();
    s.call(&Probe::fn_focusIt);
    s.frames(10);
    EXPECT2(s->taH() > 300.0f, "the text overflows the 200 dp view (" + num(s->taH()) + ")");
    EXPECT2(s->taCursor() == 0, "the area's caret is at the start (" + num(s->taCursor()) + ")");
    EXPECT2(s->svOffset() < 0.5f, "the view is at its top (offset " + num(s->svOffset()) + ")");
}

// The editor is reused: scrolled down from last time, then written again.
DIL_TEST(TextAreaTop, rewritten_after_a_scroll_opens_at_top)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_open);
    s.settle();
    s.call(&Probe::fn_scrollDown);
    s.frames(5);
    EXPECT2(s->svOffset() > 50.0f, "scrolled down first (" + num(s->svOffset()) + ")");
    s.call(&Probe::fn_open);
    s.call(&Probe::fn_focusIt);
    s.frames(10);
    EXPECT2(s->taCursor() == 0, "the area's caret is at the start (" + num(s->taCursor()) + ")");
    EXPECT2(s->svOffset() < 0.5f, "the view went back to its top (offset " + num(s->svOffset()) + ")");
}

// TextInput keeps the caret at the end of written text.
DIL_TEST(TextAreaTop, text_field_caret_stays_at_end)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_open);
    s.settle();
    EXPECT2(s->tfCursor() == s->tfLength(),
            "the field's caret is at the end (" + num(s->tfCursor()) + " of " + num(s->tfLength()) + ")");
}
