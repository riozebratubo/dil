// A TextArea in a ScrollView, as an app's profile text editor holds one:
// text that overflows the 200 dp view must scroll under a finger
// does. Reported 2026-10-05 that DIL's does not.
//
//   .\tests\regress\textarea-scroll-1005\textarea-scroll-probe-dtest.ps1
#include "textarea-scroll-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

template <class S>
void dump(S& s, const char* when)
{
    const dil::Rect r = s.find("#contentScroll").rect();
    const dil::Rect t = s.find("#textAreaProfile").rect();
    printf("  [%s] view %.1f,%.1f %.1fx%.1f  area %.1f,%.1f %.1fx%.1f  offset %.1f contentH %.1f "
           "taH %.1f implicitH %.1f contentHeight %.1f\n",
           when, r.x, r.y, r.w, r.h, t.x, t.y, t.w, t.h, (float)s->svOffset(), (float)s->svContentH(),
           (float)s->taH(), (float)s->taImplicitH(), (float)s->taContentH());
}

template <class S>
void drag_up(S& s)
{
    const dil::Rect r = s.find("#contentScroll").rect();
    s.swipe_at(r.x + r.w * 0.5f, r.y + r.h - 20.0f, 0.0f, -150.0f, 400);
    s.settle();
}

} // namespace

DIL_TEST(TextAreaScroll, many_lines_scroll)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_setManyLines);
    EXPECT2(s.settle(), "the text settles");
    dump(s, "40 lines");
    EXPECT2(s->taH() > 300.0f, "the area grows past the 200 dp view");
    drag_up(s);
    dump(s, "after drag");
    EXPECT2(s->svOffset() > 50.0f, "a finger drag scrolls it");
}

DIL_TEST(TextAreaScroll, long_line_scroll)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_setOneLongLine);
    EXPECT2(s.settle(), "the text settles");
    dump(s, "one long line");
    EXPECT2(s->taH() > 300.0f, "the wrapped area grows past the 200 dp view");
    drag_up(s);
    dump(s, "after drag");
    EXPECT2(s->svOffset() > 50.0f, "a finger drag scrolls it");
}

DIL_TEST(TextAreaScroll, wheel_scrolls)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_setOneLongLine);
    EXPECT2(s.settle(), "the text settles");
    const dil::Rect r = s.find("#contentScroll").rect();
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, -1.0f);
    s.settle();
    dump(s, "after wheel");
    EXPECT2(s->svOffset() > 10.0f, "a wheel notch scrolls it");
}

DIL_TEST(TextAreaScroll, filled_while_hidden)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_hide);
    s.settle();
    s.call(&ui::TextAreaScrollProbe::fn_setOneLongLine);
    s.settle();
    s.call(&ui::TextAreaScrollProbe::fn_show);
    EXPECT2(s.settle(), "the page settles");
    dump(s, "shown after fill");
    EXPECT2(s->taH() > 300.0f, "the wrapped area grows past the view");
    drag_up(s);
    dump(s, "after drag");
    EXPECT2(s->svOffset() > 50.0f, "a finger drag scrolls it");
}

// The report of 2026-10-05: typing a new line past the bottom of the view
// left the caret out of sight; the view follows it down.
DIL_TEST(TextAreaScroll, typing_follows_caret)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_focusIt);
    s.frames(5);
    for (int i = 0; i < 12; ++i)
    {
        s.type("line " + std::to_string(i));
        s.key(dil::keys::Key_Return, 0, "\n");
        s.frames(4);
    }
    s.frames(5);
    dump(s, "typed 12 lines");
    const dil::Rect v = s.find("#contentScroll").rect();
    const dil::Rect t = s.find("#textAreaProfile").rect();
    EXPECT2(s->taH() > v.h + 10.0f, "the typed lines overflow the view");
    // The caret is on the last line: the area's bottom is in the view.
    EXPECT2(t.y + t.h <= v.y + v.h + 1.0f, "the view followed the caret to the bottom");
}

// And the wheel, on the editor as the screen has it: focused.
DIL_TEST(TextAreaScroll, wheel_scrolls_focused)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_setManyLines);
    s.call(&ui::TextAreaScrollProbe::fn_focusIt);
    s.frames(60);
    dump(s, "focused");
    const float was = (float)s->svOffset();
    const dil::Rect r = s.find("#contentScroll").rect();
    // Written text opens at its top (TextEdit, 2026-10-09): the caret is
    // on line 1, so the wheel goes away from it, and the view must not follow
    // the caret back.
    s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, -1.0f);   // towards the bottom
    s.frames(60);
    dump(s, "after wheel down");
    EXPECT2(s->svOffset() > was + 10.0f, "a wheel notch scrolls it while focused, and it stays");
}

DIL_TEST(TextAreaScroll, focused_scroll)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_setManyLines);
    s.call(&ui::TextAreaScrollProbe::fn_focusIt);
    s.frames(60);   // focused, the caret blinks: never settles
    dump(s, "focused");
    const float was = (float)s->svOffset();

    // Away from the caret: written text opens at its top with the caret on
    // line 1 (TextEdit, 2026-10-09), so the drag goes towards the end.
    const dil::Rect r = s.find("#contentScroll").rect();
    s.swipe_at(r.x + r.w * 0.5f, r.y + r.h - 20.0f, 0.0f, -150.0f, 400);
    dump(s, "just after drag up");
    s.advance(1000);
    dump(s, "1 s after drag up");
    EXPECT2(s->svOffset() > was + 50.0f, "a finger drag scrolls it while focused, and it stays");
}

// Reported 2026-10-07: scrolling moved the TextArea's box (its border) with
// the text. the reference hands a TextArea's background to the Flickable it is in, so the
// box stays on the view and only the text scrolls.
DIL_TEST(TextAreaScroll, box_stays_on_view)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_setManyLines);
    EXPECT2(s.settle(), "the text settles");
    drag_up(s);
    dump(s, "after drag");
    EXPECT2(s->svOffset() > 50.0f, "a finger drag scrolls it");
    const dil::Rect v = s.find("#contentScroll").rect();
    const dil::Rect b = s->textAreaProfile().boxHolder().frame;
    printf("  box %.1f,%.1f %.1fx%.1f\n", b.x, b.y, b.w, b.h);
    EXPECT2(fabsf(b.y - v.y) < 1.0f && fabsf(b.h - v.h) < 1.0f, "the box is the view's, not the text's");
}

// Reported 2026-10-07: the caret's touch handle, drawn over everything, stayed
// on the screen when its line scrolled out of the view -- over the rest of the
// app. It goes once the line has left the view and comes back with it.
DIL_TEST(TextAreaScroll, handle_hides_out_of_view)
{
    Screen<ui::TextAreaScrollProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::TextAreaScrollProbe::fn_setManyLines);
    EXPECT2(s.settle(), "the text settles");
    const dil::Rect v = s.find("#contentScroll").rect();
    s.tap(v.x + 40.0f, v.y + 30.0f);   // scale 1: px are dp; a finger: the caret on line 1 gets its handle
    s.frames(5);
    dil::Item&      holder = s->textAreaProfile().editHolder();
    dil::TextInput& edit   = *static_cast<dil::TextInput*>(static_cast<dil::StackLayout&>(holder).children[0]);
    EXPECT2(edit.handles_shown(), "a tap shows the caret's handle");
    const dil::Rect h0 = edit.handle_rect(0);
    printf("  handle in view %.1f,%.1f %.1fx%.1f\n", h0.x, h0.y, h0.w, h0.h);
    EXPECT2(h0.w > 0.0f, "the handle is placed while its line shows");

    // Focused, the caret blinks and nothing settles: frames, not settle().
    for (int i = 0; i < 2; ++i)
    {
        s.swipe_at(v.x + v.w * 0.5f, v.y + v.h - 20.0f, 0.0f, -150.0f, 400);
        s.frames(60);
    }
    dump(s, "dragged up twice");
    EXPECT2(edit.handles_shown(), "a drag leaves the handle up (only hidden)");
    const dil::Rect h1 = edit.handle_rect(0);
    printf("  handle scrolled out %.1f,%.1f %.1fx%.1f\n", h1.x, h1.y, h1.w, h1.h);
    EXPECT2(h1.w <= 0.0f, "the handle is gone once its line has left the view");

    s.call(&ui::TextAreaScrollProbe::fn_scrollTop);
    s.frames(5);
    dump(s, "back to the top");
    EXPECT2(edit.handle_rect(0).w > 0.0f, "and back with it");
}
