// Mouse selection probe (2026-10-09): a mouse dragged across an editor's text
// selects it, and the SwipeView (or ScrollView) around it does not take the
// drag; a finger still swipes the page. See textsel-swipe-1009.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir textsel-swipe-1009 -Dil textsel-swipe-1009.dil -Cpp textsel_swipe_1009_dtest.cpp
#include "textsel-swipe-1009.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::TextSelSwipe1009;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    return o;
}

std::string num(float v) { return std::to_string(v); }

} // namespace

DIL_TEST(TextSelSwipe, mouse_drag_selects_in_a_text_field_and_keeps_the_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#tf").rect();
    const float y = r.y + r.h * 0.6f;
    s.mouse_drag(r.x + r.w - 30.0f, y, r.x + 40.0f, y, 12);
    s.frames(30);   // (a focused editor blinks: settle() never ends)
    EXPECT2(s->page() == 0, "the page stays put: page " + num((float)s->page()));
    EXPECT2(s->tfSel() > 10, "the drag selected the field's text: " + num((float)s->tfSel()) + " chars");
}

DIL_TEST(TextSelSwipe, mouse_drag_selects_in_a_text_area_and_keeps_the_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#ta").rect();
    const float y = r.y + 30.0f;
    s.mouse_drag(r.x + r.w - 30.0f, y, r.x + 30.0f, y, 12);   // along the first line
    s.frames(30);   // (a focused editor blinks: settle() never ends)
    EXPECT2(s->page() == 0, "the page stays put: page " + num((float)s->page()));
    EXPECT2(s->taSel() > 10, "the drag selected the area's text: " + num((float)s->taSel()) + " chars");
}

DIL_TEST(TextSelSwipe, mouse_drag_down_a_scroll_view_area_selects_not_scrolls)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_fill);
    s.settle();
    const dil::Rect r = s.find("#sv").rect();
    s.mouse_drag(r.x + 40.0f, r.y + 30.0f, r.x + 120.0f, r.y + 100.0f, 12);
    s.frames(30);   // (a focused editor blinks: settle() never ends)
    // The caret following the selection to the view's foot may reveal a few
    // px (a desktop editor's drag-scroll); a view that took the drag would
    // have moved with the pointer, 70 px.
    EXPECT2(s->svOffset() < 20.0f, "the view did not take the drag: offset " + num((float)s->svOffset()));
    EXPECT2(s->tsvSel() > 10, "the drag selected the text: " + num((float)s->tsvSel()) + " chars");
}

// A finger is still the page's: swiped across the field, the page turns.
DIL_TEST(TextSelSwipe, finger_swipe_across_the_field_still_turns_the_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#tf").rect();
    s.swipe_at(r.x + r.w - 30.0f, r.y + r.h * 0.5f, -300.0f, 0.0f, 250);
    s.settle();
    EXPECT2(s->page() == 1, "the finger turned the page: page " + num((float)s->page()));
}
