// ListView and GridView right to left (review 2026-11-05f: DIL's ListView took
// no layoutDirection and ignored LayoutMirroring, and a mirrored GridView turned
// its columns round but kept them against the left edge).
//
// the reference (the reference run, the probe's body): a horizontal list laid out right to
// left starts at the right -- item 0 ends at the view's right edge, after the
// header -- and runs leftwards; its content runs into negative x, contentX
// starting at minus the view's width and originX minus the content's width,
// indexAt taking those coordinates; atXBeginning is the left end. A grid fills
// each line from the right, against the right edge. A vertical list's rows
// stay where they are.
//
// One DIL difference, as with contentY: DIL counts a header as part of the
// content, so contentX starts at -200 where the reference's (whose 0 is after its 15 px
// header) is -185, and the content is 15 longer. Positions on screen, indexAt
// and the ends are the reference's.
//
//   .\tests\runtime-models-views\list-rtl-dtest.ps1
#include "list-rtl-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_view.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    return o;
}

// x of row `i` within its view, on screen.
float x_of(dil::ListView* v, int i)
{
    const dil::Item* it = v->item_at_index(i);
    return it ? it->frame.x - v->frame.x : -9999.0f;
}

float y_of(dil::ListView* v, int i)
{
    const dil::Item* it = v->item_at_index(i);
    return it ? it->frame.y - v->frame.y : -9999.0f;
}

} // namespace

DIL_TEST(ListRtl, a_horizontal_list_starts_at_the_right)
{
    Screen<ui::ListRtlProbe> s(opts());
    s.frames(3);
    dil::ListView* lv = s.find("#lv").as<dil::ListView>();
    COMPARE(x_of(lv, 0), 145.0f);   // expected: -40 at contentX -185
    COMPARE(x_of(lv, 1), 95.0f);
    COMPARE(x_of(lv, 2), 45.0f);
    COMPARE(lv->content_x(), -200.0f);
    COMPARE(lv->origin_x(), -1005.0f);
    VERIFY(lv->at_x_end());
    VERIFY(!lv->at_x_beginning());
    // the idiom: indexAt(x + contentX, y). Over the header, no row.
    COMPARE(lv->index_at(190.0f + lv->content_x(), 10.0f), -1);
    COMPARE(lv->index_at(100.0f + lv->content_x(), 10.0f), 1);

    // Beginning puts item 10 at the right-hand end.
    lv->position_view_at_index(10, dil::ListView::Beginning);
    s.frames(2);
    COMPARE(x_of(lv, 10), 160.0f);

    lv->position_view_at_end();
    s.frames(2);
    COMPARE(lv->content_x(), lv->origin_x());
    VERIFY(lv->at_x_beginning());
    VERIFY(!lv->at_x_end());
}

DIL_TEST(ListRtl, a_finger_dragging_right_moves_on_towards_the_end)
{
    Screen<ui::ListRtlProbe> s(opts());
    s.frames(3);
    dil::ListView* lv = s.find("#lv").as<dil::ListView>();
    const float    x0 = x_of(lv, 0);
    s.press(1, 60.0f, 25.0f);
    s.move(1, 80.0f, 25.0f);    // past the threshold: the drag starts here
    s.move(1, 130.0f, 25.0f);   // 50 further
    COMPARE(x_of(lv, 0), x0 + 50.0f);   // the content follows the finger
    COMPARE(lv->content_x(), -250.0f);
    s.release(1, 130.0f, 25.0f);
    s.frames(60);
}

DIL_TEST(ListRtl, keys_and_mirroring)
{
    Screen<ui::ListRtlProbe> s(opts());
    s.frames(3);
    dil::ListView* lv = s.find("#lv").as<dil::ListView>();
    lv->set_current_index(0);
    s.key(dil::keys::Key_Left);   // towards the next, right to left
    COMPARE(lv->current_index(), 1);
    s.key(dil::keys::Key_Right);
    COMPARE(lv->current_index(), 0);

    // LayoutMirroring on a horizontal list: as Dil.RightToLeft.
    dil::ListView* lm = s.find("#lm").as<dil::ListView>();
    COMPARE(x_of(lm, 0), 160.0f);
    COMPARE(x_of(lm, 1), 110.0f);
    COMPARE(x_of(lm, 2), 60.0f);
    COMPARE(lm->content_x(), -200.0f);

    // A vertical list keeps its rows at the left.
    dil::ListView* vl = s.find("#vl").as<dil::ListView>();
    COMPARE(x_of(vl, 0), 0.0f);
    COMPARE(y_of(vl, 1), 20.0f);
}

DIL_TEST(ListRtl, a_grid_fills_its_lines_from_the_right)
{
    Screen<ui::ListRtlProbe> s(opts());
    s.frames(3);
    dil::ListView* gv = s.find("#gv").as<dil::ListView>();
    // expected: 120 60 0 at contentX -20 -- 140 80 20 on screen.
    const float want_x[] = { 140, 80, 20, 140, 80, 20, 140 };
    const float want_y[] = { 0, 0, 0, 30, 30, 30, 60 };
    for (int i = 0; i < 7; ++i)
    {
        COMPARE(x_of(gv, i), want_x[i]);
        COMPARE(y_of(gv, i), want_y[i]);
    }
    // indexAt by the idiom (contentX is 0 here: the grid does not scroll sideways).
    COMPARE(gv->index_at(150.0f + gv->content_x(), 10.0f), 0);
    COMPARE(gv->index_at(30.0f + gv->content_x(), 40.0f), 5);
    COMPARE(gv->index_at(5.0f + gv->content_x(), 10.0f), -1);   // the 20 px left over
}
