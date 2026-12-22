// Controls review 2026-11-23c.
// Two checks failed before the fixes (typing_resets_the_highlight,
// swipe_inside_a_wide_cell); the others guard pass 34's Flickable::on_born
// and the list's HoverHandler.
//
//   .\tests\controls-core\review-1123c-dtest.ps1
#include "review-1123c-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/runtime/dil_keycodes.h"

#include <stdio.h>
#include <string>

using dil::test::Screen;
using P = ui::Review1123cProbe;
using S = Screen<P>;
namespace K = dil::keys;

namespace {
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1000.0f;
    o.height = 760.0f;
    o.scale  = 1.0f;
    return o;
}
} // namespace

// A PullToRefresh whose view is swapped (if / else) keeps a view.
DIL_TEST(Ctl1123c, pull_to_refresh_view_swap)
{
    S s(opts());
    s.frames(3);
    VERIFY(s->ptrHas());
    s->set_useA(false);
    s.frames(5);
    printf("after swap: has target %d\n", (int)s->ptrHas());
    VERIFY(s->ptrHas());
}

// An open BottomSheet whose list is swapped keeps a list.
DIL_TEST(Ctl1123c, sheet_list_swap)
{
    S s(opts());
    s.frames(2);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_openSheet(c); });
    s.frames(40);
    VERIFY(s->sheetHas());
    s->set_sheetA(false);
    s.frames(5);
    printf("after swap: has list %d\n", (int)s->sheetHas());
    VERIFY(s->sheetHas());
}

// The list opens under a resting mouse: nothing is chosen for the person.
DIL_TEST(Ctl1123c, list_opens_under_resting_mouse)
{
    S s(opts());
    s.frames(2);
    s.tap("#ac");
    s.frames(2);
    const dil::Rect f = s.find("#ac").rect();
    s.hover(f.x + 60.0f, f.y + f.h + 70.0f);
    s.frames(2);
    s.type("r");
    s.frames(5);
    VERIFY(s->autoOpen());
    printf("opened under the mouse: highlighted %d\n", s->autoHi());
    s.key(K::Key_Return);
    s.frames(3);
    printf("Return: text '%s'\n", s->autoText().c_str());
    COMPARE(s->autoText(), std::string("r"));
}

// Typing on after walking the list: Return does not take another row.
DIL_TEST(Ctl1123c, typing_resets_the_highlight)
{
    S s(opts());
    s.frames(2);
    s.tap("#ac");
    s.frames(2);
    s.hover(5.0f, 700.0f);
    s.type("Row ");
    s.frames(3);
    for (int i = 0; i < 3; ++i)
    {
        s.key(K::Key_Down);
        s.frames(2);
    }
    printf("walked to %d\n", s->autoHi());
    s.type("1");
    s.frames(3);
    printf("typed 1: highlighted %d\n", s->autoHi());
    s.key(K::Key_Return);
    s.frames(3);
    printf("Return: text '%s'\n", s->autoText().c_str());
    COMPARE(s->autoText(), std::string("Row 1"));
}

// A swipe that ends on the day it began (cells wider than 48 dp): the month
// turns, and no day of the new month is picked.
DIL_TEST(Ctl1123c, swipe_inside_a_wide_cell)
{
    S s(opts());
    s.frames(3);
    const dil::Rect g = s.find("#wide/pages").rect();
    const float cw = (float)s->wideCellW();
    printf("cell %.1f\n", cw);
    const float x = g.x + 3.0f * cw + 4.0f;
    const float y = g.y + g.h * 0.55f;
    const std::string before = s->wideText();
    const int m0 = s->wideMonth();
    s.press(0, x, y, dil::PointerDevice::Mouse);
    s.frames(1);
    for (int i = 1; i <= 6; ++i)
    {
        s.move(0, x + 9.0f * (float)i, y, dil::PointerDevice::Mouse);
        s.frames(1);
    }
    s.release(0, x + 54.0f, y, dil::PointerDevice::Mouse);
    s.frames(5);
    printf("month %d -> %d, date %s -> %s\n", m0, s->wideMonth(), before.c_str(), s->wideText().c_str());
    COMPARE(s->wideText(), before);
    COMPARE(s->wideMonth(), m0 - 1);
}

