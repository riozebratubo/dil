// Drives tests\net-req\gesture-probe.dil with no window: a combo box that has
// to close when its own box is tapped again, and rows that have to swipe
// sideways inside a page that scrolls up and down.
//
//   tests\net-req\screen-test.ps1 -Name gesture-probe
//
// Scale 1, so a dp is a px and the drag threshold is 8 px.
#include "gesture-probe.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_flick.h"

#include <math.h>
#include <stdio.h>

#include <string>

namespace {

const float     kDt   = 1.0f / 60.0f;
const float     kScale = 1.0f;
const dil::Rect kRegion{ 0.0f, 0.0f, 400.0f, 800.0f };
double          g_now = 0.0;

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void near_abs(float got, float want, float tol, const std::string& what)
{
    ++checks;
    if (fabsf(got - want) <= tol)
        return;
    ++failures;
    printf("FAIL %s: got %.3f, want %.3f +/- %.3f\n", what.c_str(), (double)got,
           (double)want, (double)tol);
}

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(kRegion, kScale);
    s.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(C& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
}

template <class C>
void press(C& s, float x, float y)
{
    dil::input::press(1, x, y, g_now);
    frame(s);
}

template <class C>
void move(C& s, float x, float y)
{
    dil::input::move(1, x, y, g_now);
    frame(s);
}

template <class C>
void release(C& s, float x, float y)
{
    dil::input::release(1, x, y, g_now);
    frame(s);
}

template <class C>
void tap(C& s, float x, float y)
{
    press(s, x, y);
    release(s, x, y);
    frames(s, 2);
}

dil::Vec2 middle(const dil::Rect& r)
{
    return dil::Vec2(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
}

} // namespace

int main()
{
    ui::GestureProbe s;
    frames(s, 6);

    dil::ScrollView& page = static_cast<dil::ScrollView&>(s.page());

    // ---- the combo box ----------------------------------------------------
    {
        const dil::Vec2 at = middle(s.box().root().frame);

        tap(s, at.x, at.y);
        check(s.box().opened(), "tapping the box opens its list");

        tap(s, at.x, at.y);
        check(!s.box().opened(), "tapping it again closes the list");

        // And it stays closed: the press that dismissed it must not also
        // reach the box and open it straight back up.
        frames(s, 6);
        check(!s.box().opened(), "and it stays closed");

        tap(s, at.x, at.y);
        check(s.box().opened(), "a third tap opens it once more");
        tap(s, at.x, at.y);
        check(!s.box().opened(), "and a fourth closes it");
        frames(s, 4);
    }

    // ---- and a menu hanging from a button ---------------------------------
    {
        const dil::Vec2 at = middle(s.menuButton().root().frame);

        tap(s, at.x, at.y);
        check(s.more().opened(), "tapping the button opens the menu");
        tap(s, at.x, at.y);
        check(!s.more().opened(), "tapping it again closes the menu");
        frames(s, 6);
        check(!s.more().opened(), "and it stays closed");
    }

    // ---- a row swiped sideways inside a page that scrolls -----------------
    {
        page.set_offset(0.0f);
        frames(s, 2);
        const dil::Vec2 at = middle(s.rowA().root().frame);

        press(s, at.x, at.y);
        // Sideways, with the drift a real finger has.
        for (int i = 1; i <= 8; ++i)
            move(s, at.x - 10.0f * (float)i, at.y + 1.5f * (float)i);

        check(s.rowA().swipe_position() < -0.1f, "the row follows the finger sideways");
        near_abs(page.offset(), 0.0f, 0.01f, "and the page has not scrolled");
        check(!page.dragging(), "the page never took the gesture");

        // Let go past halfway: the row stays open.
        release(s, at.x - 90.0f, at.y + 14.0f);
        frames(s, 30);
        near_abs(s.rowA().swipe_position(), -1.0f, 0.02f, "past halfway it stays open");
        check(s.opened() >= 1, "and said so");

        // Tapping an open row closes it.
        tap(s, at.x, at.y);
        frames(s, 30);
        near_abs(s.rowA().swipe_position(), 0.0f, 0.02f, "a tap on an open row closes it");
        near_abs((float)s.rowTaps(), 0.0f, 0.01f, "and is not also a click");
    }

    // ---- a short, fast flick opens it too ---------------------------------
    {
        page.set_offset(0.0f);
        frames(s, 2);
        const dil::Vec2 at = middle(s.rowA().root().frame);

        press(s, at.x, at.y);
        float x = at.x;
        for (int i = 1; i <= 5; ++i)
        {
            x -= 12.0f;   // 720 px a second, well past the escape velocity
            move(s, x, at.y);
        }
        const float got = s.rowA().swipe_position();
        check(got < 0.0f && got > -0.4f, "a short flick has not gone far");
        release(s, x - 12.0f, at.y);
        frames(s, 30);
        near_abs(s.rowA().swipe_position(), -1.0f, 0.02f, "but it opens anyway");
    }

    // ---- one row open at a time -------------------------------------------
    {
        const dil::Vec2 at = middle(s.rowB().root().frame);
        press(s, at.x, at.y);
        for (int i = 1; i <= 10; ++i)
            move(s, at.x - 12.0f * (float)i, at.y);
        release(s, at.x - 132.0f, at.y);
        frames(s, 30);
        near_abs(s.rowB().swipe_position(), -1.0f, 0.02f, "the second row opened");
        near_abs(s.rowA().swipe_position(), 0.0f, 0.02f, "and the first one shut itself");
    }

    // Shut the row that the last case left open, so what follows starts
    // from a page with nothing swiped.
    {
        page.set_offset(0.0f);
        frames(s, 2);
        const dil::Vec2 at = middle(s.rowB().root().frame);
        tap(s, at.x, at.y);
        frames(s, 30);
        near_abs(s.rowB().swipe_position(), 0.0f, 0.02f, "both rows are shut again");
    }

    // ---- a drag down the page still scrolls it ----------------------------
    {
        page.set_offset(0.0f);
        frames(s, 2);
        const dil::Vec2 at = middle(s.rowB().root().frame);

        press(s, at.x, at.y);
        for (int i = 1; i <= 8; ++i)
            move(s, at.x + 2.0f * (float)i, at.y - 12.0f * (float)i);
        check(page.dragging(), "mostly up and down: the page takes it");
        check(page.offset() > 40.0f, "and scrolls");
        near_abs(s.rowB().swipe_position(), 0.0f, 0.02f, "the row stayed put");
        release(s, at.x + 18.0f, at.y - 108.0f);
        frames(s, 120);
    }

    // ---- a drag that starts sideways and comes round ----------------------
    //
    // On a row that does not swipe, nothing claims the sideways lead, so the
    // page is free to take the gesture once the finger turns along its axis.
    {
        page.set_offset(0.0f);
        frames(s, 4);
        const dil::Rect  row  = s.rowB().root().frame;
        const dil::Vec2  at{ row.x + row.w * 0.5f, row.y + row.h * 2.5f };

        press(s, at.x, at.y);
        move(s, at.x + 30.0f, at.y - 12.0f);   // sideways leads
        check(!page.dragging(), "sideways leads: the page keeps out of it");
        move(s, at.x + 30.0f, at.y - 60.0f);   // now it is up and down
        check(page.dragging(), "round it comes, and the page takes it");
        release(s, at.x + 30.0f, at.y - 60.0f);
        frames(s, 120);
    }

    // ---- a row that has claimed the swipe keeps it ------------------------
    //
    // Android's rule the other way round: once ItemTouchHelper has picked the
    // row, the list cannot intercept, however far up the finger then goes.
    {
        page.set_offset(0.0f);
        frames(s, 4);
        const dil::Vec2 at = middle(s.rowB().root().frame);

        press(s, at.x, at.y);
        // Sideways leads, so this is the move the row claims on. It does not
        // move the row itself: the slop is taken off, as Android does.
        move(s, at.x - 30.0f, at.y - 10.0f);
        check(s.rowB().swiping(), "the row claimed the swipe");
        move(s, at.x - 50.0f, at.y - 10.0f);
        check(s.rowB().swipe_position() < 0.0f, "and moves from there");
        for (int i = 1; i <= 8; ++i)
            move(s, at.x - 30.0f, at.y - 10.0f - 20.0f * (float)i);
        check(!page.dragging(), "and the page cannot take it back");
        near_abs(page.offset(), 0.0f, 0.01f, "so the page did not scroll");
        release(s, at.x - 30.0f, at.y - 170.0f);
        frames(s, 40);
    }

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
