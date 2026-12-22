// gesture-probe.cpp ported onto dil/test. Same combo box,
// menu and swipeable-row-inside-a-scrolling-page checks against
// tests/net-req/gesture-probe.dil, now one DIL_TEST with dil/test's own
// Screen<T> instead of gesture-probe.cpp's hand-rolled frame()/press()/
// move()/release()/tap(). gesture-probe.cpp stays as it is (its .ps1 is
// tests\net-req\screen-test.ps1 -Name gesture-probe); unlike the seven other
// v14/v9/v10/v11 "-probe" files this plan looked at, this one has real
// pass/fail checks (check()/near_abs()), which is why it is ported rather
// than left as a manual probe.
//
// One DIL_TEST, not several: every section here relies on the page/row state
// the previous section left behind (an open row, a scroll offset, a shut
// combo box), exactly as models_dtest.cpp (T8) and req_element_dtest.cpp (T2)
// were kept as one continuous flow for the same reason.
//
// Scale 1.0, matching gesture-probe.cpp's own kScale: a dp is a px, so every
// coordinate below is exactly what gesture-probe.cpp itself used.
//
//   .\tests\net-req\gesture-probe-dtest.ps1

#include "gesture-probe.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_flick.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 800.0f;
    o.scale  = 1.0f;
    o.dt     = 1.0f / 60.0f;
    return o;
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

void near_abs(float got, float want, float tol, const std::string& what)
{
    char b[96];
    snprintf(b, sizeof b, " (got %.3f, want %.3f +/- %.3f)", (double)got, (double)want,
              (double)tol);
    check(fabsf(got - want) <= tol, what + b);
}

dil::Vec2 middle(const dil::Rect& r)
{
    return dil::Vec2(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
}

} // namespace

DIL_TEST(GestureProbe, whole_flow)
{
    Screen<ui::GestureProbe> s(opts());
    s.frames(6);

    dil::ScrollView& page = static_cast<dil::ScrollView&>(s->page());

    // ---- the combo box ----------------------------------------------------
    {
        const dil::Vec2 at = middle(s->box().root().frame);

        s.tap(at.x, at.y);
        check(s->box().opened(), "tapping the box opens its list");

        s.tap(at.x, at.y);
        check(!s->box().opened(), "tapping it again closes the list");

        // And it stays closed: the press that dismissed it must not also
        // reach the box and open it straight back up.
        s.frames(6);
        check(!s->box().opened(), "and it stays closed");

        s.tap(at.x, at.y);
        check(s->box().opened(), "a third tap opens it once more");
        s.tap(at.x, at.y);
        check(!s->box().opened(), "and a fourth closes it");
        s.frames(4);
    }

    // ---- and a menu hanging from a button ---------------------------------
    {
        const dil::Vec2 at = middle(s->menuButton().root().frame);

        s.tap(at.x, at.y);
        check(s->more().opened(), "tapping the button opens the menu");
        s.tap(at.x, at.y);
        check(!s->more().opened(), "tapping it again closes the menu");
        s.frames(6);
        check(!s->more().opened(), "and it stays closed");
    }

    // ---- a row swiped sideways inside a page that scrolls -----------------
    {
        page.set_offset(0.0f);
        s.frames(2);
        const dil::Vec2 at = middle(s->rowA().root().frame);

        s.press(1, at.x, at.y);
        // Sideways, with the drift a real finger has.
        for (int i = 1; i <= 8; ++i)
            s.move(1, at.x - 10.0f * (float)i, at.y + 1.5f * (float)i);

        check(s->rowA().swipe_position() < -0.1f, "the row follows the finger sideways");
        near_abs(page.offset(), 0.0f, 0.01f, "and the page has not scrolled");
        check(!page.dragging(), "the page never took the gesture");

        // Let go past halfway: the row stays open.
        s.release(1, at.x - 90.0f, at.y + 14.0f);
        s.frames(30);
        near_abs(s->rowA().swipe_position(), -1.0f, 0.02f, "past halfway it stays open");
        check(s->opened() >= 1, "and said so");

        // Tapping an open row closes it.
        s.tap(at.x, at.y);
        s.frames(30);
        near_abs(s->rowA().swipe_position(), 0.0f, 0.02f, "a tap on an open row closes it");
        near_abs((float)s->rowTaps(), 0.0f, 0.01f, "and is not also a click");
    }

    // ---- a short, fast flick opens it too ---------------------------------
    {
        page.set_offset(0.0f);
        s.frames(2);
        const dil::Vec2 at = middle(s->rowA().root().frame);

        s.press(1, at.x, at.y);
        float x = at.x;
        for (int i = 1; i <= 5; ++i)
        {
            x -= 12.0f;   // 720 px a second, well past the escape velocity
            s.move(1, x, at.y);
        }
        const float got = s->rowA().swipe_position();
        check(got < 0.0f && got > -0.4f, "a short flick has not gone far");
        s.release(1, x - 12.0f, at.y);
        s.frames(30);
        near_abs(s->rowA().swipe_position(), -1.0f, 0.02f, "but it opens anyway");
    }

    // ---- one row open at a time -------------------------------------------
    {
        const dil::Vec2 at = middle(s->rowB().root().frame);
        s.press(1, at.x, at.y);
        for (int i = 1; i <= 10; ++i)
            s.move(1, at.x - 12.0f * (float)i, at.y);
        s.release(1, at.x - 132.0f, at.y);
        s.frames(30);
        near_abs(s->rowB().swipe_position(), -1.0f, 0.02f, "the second row opened");
        near_abs(s->rowA().swipe_position(), 0.0f, 0.02f, "and the first one shut itself");
    }

    // Shut the row that the last case left open, so what follows starts
    // from a page with nothing swiped.
    {
        page.set_offset(0.0f);
        s.frames(2);
        const dil::Vec2 at = middle(s->rowB().root().frame);
        s.tap(at.x, at.y);
        s.frames(30);
        near_abs(s->rowB().swipe_position(), 0.0f, 0.02f, "both rows are shut again");
    }

    // ---- a drag down the page still scrolls it ----------------------------
    {
        page.set_offset(0.0f);
        s.frames(2);
        const dil::Vec2 at = middle(s->rowB().root().frame);

        s.press(1, at.x, at.y);
        for (int i = 1; i <= 8; ++i)
            s.move(1, at.x + 2.0f * (float)i, at.y - 12.0f * (float)i);
        check(page.dragging(), "mostly up and down: the page takes it");
        check(page.offset() > 40.0f, "and scrolls");
        near_abs(s->rowB().swipe_position(), 0.0f, 0.02f, "the row stayed put");
        s.release(1, at.x + 18.0f, at.y - 108.0f);
        s.frames(120);
    }

    // ---- a drag that starts sideways and comes round ----------------------
    //
    // On a row that does not swipe, nothing claims the sideways lead, so the
    // page is free to take the gesture once the finger turns along its axis.
    {
        page.set_offset(0.0f);
        s.frames(4);
        const dil::Rect  row  = s->rowB().root().frame;
        const dil::Vec2  at{ row.x + row.w * 0.5f, row.y + row.h * 2.5f };

        s.press(1, at.x, at.y);
        s.move(1, at.x + 30.0f, at.y - 12.0f);   // sideways leads
        check(!page.dragging(), "sideways leads: the page keeps out of it");
        s.move(1, at.x + 30.0f, at.y - 60.0f);   // now it is up and down
        check(page.dragging(), "round it comes, and the page takes it");
        s.release(1, at.x + 30.0f, at.y - 60.0f);
        s.frames(120);
    }

    // ---- a row that has claimed the swipe keeps it ------------------------
    //
    // Android's rule the other way round: once ItemTouchHelper has picked the
    // row, the list cannot intercept, however far up the finger then goes.
    {
        page.set_offset(0.0f);
        s.frames(4);
        const dil::Vec2 at = middle(s->rowB().root().frame);

        s.press(1, at.x, at.y);
        // Sideways leads, so this is the move the row claims on. It does not
        // move the row itself: the slop is taken off, as Android does.
        s.move(1, at.x - 30.0f, at.y - 10.0f);
        check(s->rowB().swiping(), "the row claimed the swipe");
        s.move(1, at.x - 50.0f, at.y - 10.0f);
        check(s->rowB().swipe_position() < 0.0f, "and moves from there");
        for (int i = 1; i <= 8; ++i)
            s.move(1, at.x - 30.0f, at.y - 10.0f - 20.0f * (float)i);
        check(!page.dragging(), "and the page cannot take it back");
        near_abs(page.offset(), 0.0f, 0.01f, "so the page did not scroll");
        s.release(1, at.x - 30.0f, at.y - 170.0f);
        s.frames(40);
    }
}
