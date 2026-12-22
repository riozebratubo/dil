// A SwipeDelegate inside an open Drawer (found building samples/calculatortheme,
// 2026-10-06): each check states the CORRECT behaviour, so a FAIL is the bug
// confirmed and, once fixed, this is its regression suite.
//
//   .\tests\apps-calculatortheme\drawer-swipe-dtest.ps1
#include "drawer-swipe-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;

namespace {

void near(float got, float want, const std::string& what, float tol = 0.01f)
{
    EXPECT2(fabsf(got - want) <= tol,
            what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

const float kScale = 2.8125f;

// find() answers in device px; the drives take dp.
float cy(const dil::Rect& r) { return (r.y + r.h * 0.5f) / kScale; }

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 900.0f;
    o.scale  = kScale;    // a phone's; the drives below speak dp
    return o;
}

} // namespace

// The control: a row on the screen, swiped left, opens.
DIL_TEST(DrawerSwipe, row_outside_a_drawer_swipes)
{
    Screen<ui::DrawerSwipeProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#outside").rect();
    s.swipe_at(250.0f, cy(r), -180.0f, 0.0f, 400);
    EXPECT2(s.settle(), "the swipe settles");
    near((float)s->outsidePos(), -1.0f, "the row outside opened");
}

// A row in the drawer's own layout, swiped left: it opens, and the drawer
// stays out.
DIL_TEST(DrawerSwipe, row_in_a_drawer_swipes)
{
    Screen<ui::DrawerSwipeProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::DrawerSwipeProbe::fn_drOpen);
    EXPECT2(s.settle(), "the drawer settles");
    near((float)s->drPos(), 1.0f, "the drawer is out");

    const dil::Rect r = s.find("#inDrawer").rect();
    s.swipe_at(250.0f, cy(r), -180.0f, 0.0f, 400);
    EXPECT2(s.settle(), "the swipe settles");
    near((float)s->inDrawerPos(), -1.0f, "the row in the drawer opened");
    near((float)s->drPos(), 1.0f, "the drawer is still out");
}

// A row of a ListView in the drawer: the same, and a short swipe neither
// clicks the row nor shuts the drawer.
DIL_TEST(DrawerSwipe, list_row_in_a_drawer_swipes)
{
    Screen<ui::DrawerSwipeProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&ui::DrawerSwipeProbe::fn_drOpen);
    EXPECT2(s.settle(), "the drawer settles");

    EXPECT2(s->listH() > 100.0f, "the list has room (height " + std::to_string(s->listH()) + ")");
    // find() cannot name one copy of a delegate: the list sits right under
    // the drawer's own row, and its rows are as tall, so row 1 is a row and a
    // half below that one's bottom.
    const dil::Rect own = s.find("#inDrawer").rect();
    const dil::Rect r{ own.x, own.y + own.h * 2.0f, own.w, own.h };
    s.swipe_at(250.0f, cy(r), -60.0f, 0.0f, 300);
    EXPECT2(s.settle(), "the short swipe settles");
    near((float)s->drPos(), 1.0f, "a short swipe leaves the drawer out");
    EXPECT_COMPARE((int)s->rowClicks(), 0);

    s.swipe_at(250.0f, cy(r), -180.0f, 0.0f, 400);
    EXPECT2(s.settle(), "the swipe settles");
    near((float)s->drPos(), 1.0f, "the drawer is still out");
    EXPECT_COMPARE((int)s->rowClicks(), 0);
    EXPECT2(s->listRow1Pos() < -0.99f,
            "the list row opened (swipe.position " + std::to_string(s->listRow1Pos()) + ")");
}

// The calculator's way in: a tap on a ToolButton opens the drawer, then the
// row in it is swiped. The tap's press must not leave anything holding the
// next gesture.
DIL_TEST(DrawerSwipe, row_swipes_after_a_tap_opened_the_drawer)
{
    Screen<ui::DrawerSwipeProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.tap("#opener");
    EXPECT2(s.settle(), "the drawer settles");
    near((float)s->drPos(), 1.0f, "the tap opened the drawer");

    const dil::Rect r = s.find("#inDrawer").rect();
    s.swipe_at(250.0f, cy(r), -180.0f, 0.0f, 400);
    EXPECT2(s.settle(), "the swipe settles");
    near((float)s->inDrawerPos(), -1.0f, "the row in the drawer opened");
    near((float)s->drPos(), 1.0f, "the drawer is still out");
}
