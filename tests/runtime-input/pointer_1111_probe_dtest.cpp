// The pointer as the reference has it (pointer-1111-probe.dil): composed events
// that go on down, what a hovering mouse is over, a mouse with a button held,
// and a TapHandler inside a MouseArea. Each expectation is what is expected in
// the comparison of 2026-11-11e unless it says otherwise; the comment beside a
// check is what DIL said before.
//
//   .\tests\runtime-input\pointer-1111-dtest.ps1
#include "pointer-1111-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

const dil::PointerDevice kMouse = dil::PointerDevice::Mouse;

// A mouse, as the desktop hosts feed one (dil_desktop_host.cpp): hover events
// with no button down, moves with one.
template <class T>
void hover(Screen<T>& s, float x, float y)
{
    dil::input::hover(x, y, s.now(), kMouse, s.session());
    s.frames(2);
}

template <class T>
void down(Screen<T>& s, float x, float y)
{
    dil::input::press(0, x, y, s.now(), kMouse, dil::kLeftButton, 1.0f, s.session());
    s.frames(2);
}

template <class T>
void drag(Screen<T>& s, float x, float y)
{
    dil::input::move(0, x, y, s.now(), kMouse, 1.0f, s.session());
    s.frames(2);
}

template <class T>
void up(Screen<T>& s, float x, float y)
{
    dil::input::release(0, x, y, s.now(), kMouse, dil::kLeftButton, s.session());
    s.frames(2);
}

template <class T>
void click(Screen<T>& s, float x, float y)
{
    down(s, x, y);
    up(s, x, y);
    s.idle(700);   // the next one is no double click
    s.frames(2);
}

template <class T>
std::string take(Screen<T>& s)
{
    const std::string log = s->log();
    s.call_with([&](T& p, const dil::Ctx& c) { p.fn_clear(c); });
    return log;
}

} // namespace

DIL_TEST(Pointer1111, a_click_not_kept_goes_on_to_the_area_beneath)
{
    using P = ui::Pointer1111Propagate;
    Screen<P> s(opts());
    s.frames(3);

    // The handler says accepted = false left of 100: on to `bottom`.
    click(s, 80.0f, 50.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("middle bottom "));   // "middle "
    // Kept: no further.
    click(s, 120.0f, 50.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("middle "));
    // No onClicked on top: the click goes straight on, to each in turn.
    click(s, 20.0f, 50.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("press middle bottom "));   // "press "
    // Without propagateComposedEvents nothing goes on.
    click(s, 170.0f, 50.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("keeps "));
}

DIL_TEST(Pointer1111, a_double_click_and_a_hold_go_on_too)
{
    using P = ui::Pointer1111Propagate;
    Screen<P> s(opts());
    s.frames(3);

    // Two quick clicks on `top`, which has no handler for either.
    down(s, 20.0f, 50.0f);
    up(s, 20.0f, 50.0f);
    down(s, 20.0f, 50.0f);
    up(s, 20.0f, 50.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("press middle bottom press bottom2 middle bottom "));
    s.idle(700);
    s.frames(2);

    // Held on `top`: the hold is `bottom`'s, and then it is no click.
    down(s, 20.0f, 50.0f);
    s.advance(900);
    up(s, 20.0f, 50.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("press bottomHold "));   // "press ": then a click nobody heard
}

DIL_TEST(Pointer1111, an_area_that_hovers_keeps_it_from_what_it_covers)
{
    using P = ui::Pointer1111Hover;
    Screen<P> s(opts());
    s.frames(3);

    // Over `under` alone.
    hover(s, 20.0f, 50.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("+under "));
    // Over `card`, which lies on `under`: `under` is covered.
    hover(s, 150.0f, 80.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("-under +card "));   // "+card ": both hovered
    DIL_EXPECT_COMPARE(s->underHovered(), false);                // true
    DIL_EXPECT_COMPARE(s->cardHovered(), true);
    // Over `button` inside `card`: both, the innermost said first.
    hover(s, 70.0f, 20.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("+button "));
    DIL_EXPECT_COMPARE(s->cardHovered(), true);
    DIL_EXPECT_COMPARE(s->underHovered(), false);
    // Away: left in the order they were hovered in.
    hover(s, 280.0f, 150.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("-button -card "));   // "-card -button "
    // An area that does not follow hovering hides nothing.
    hover(s, 50.0f, 150.0f);
    DIL_EXPECT_COMPARE(s->lowHovered(), true);
}

DIL_TEST(Pointer1111, what_the_pointer_leaves_hears_so_before_what_it_enters)
{
    using P = ui::Pointer1111Held;
    Screen<P> s(opts());
    s.frames(3);

    // `onExited: hovered = -1` beside `onEntered: hovered = index`: going up
    // the rows, the row entered was told before the one left (the order they
    // were made in), and nothing was left hovered.
    hover(s, 50.0f, 75.0f);
    DIL_EXPECT_COMPARE(s->hovered(), 1);
    hover(s, 50.0f, 25.0f);
    DIL_EXPECT_COMPARE(take(s), std::string("+b -b +a "));   // "+b +a -b "
    DIL_EXPECT_COMPARE(s->hovered(), 0);                     // -1
    hover(s, 50.0f, 75.0f);
    DIL_EXPECT_COMPARE(s->hovered(), 1);
}

DIL_TEST(Pointer1111, a_held_mouse_is_where_it_is_not_where_it_was_pressed)
{
    using P = ui::Pointer1111Held;
    Screen<P> s(opts());
    s.frames(3);

    // Pressed on `a` and dragged off it: no longer over it. The hovering
    // position stayed where the press began, so a frame later `a` was told
    // it was hovered again (exited, entered, and containsMouse true).
    hover(s, 50.0f, 25.0f);
    down(s, 50.0f, 25.0f);
    take(s);
    drag(s, 200.0f, 150.0f);
    s.frames(3);
    DIL_EXPECT_COMPARE(take(s), std::string("-a "));   // "-a +a "
    DIL_EXPECT_COMPARE(s->aHovered(), false);          // true
    DIL_EXPECT_COMPARE(s->aPressed(), true);
    // Over `b` with `a` still holding the point: `b` is not hovered meanwhile.
    drag(s, 50.0f, 75.0f);
    DIL_EXPECT_COMPARE(s->bHovered(), false);
    // Let go there: now it is, without the mouse moving again.
    up(s, 50.0f, 75.0f);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->bHovered(), true);    // false, and `a` true: hovered where the press began
    DIL_EXPECT_COMPARE(s->aHovered(), false);
    DIL_EXPECT_COMPARE(s->hovered(), 1);
}

DIL_TEST(Pointer1111, a_press_nothing_took_still_hovers_what_it_passes)
{
    using P = ui::Pointer1111Held;
    Screen<P> s(opts());
    s.frames(3);

    // Down on the bare part of the screen and across the rows.
    hover(s, 250.0f, 150.0f);
    down(s, 250.0f, 150.0f);
    drag(s, 50.0f, 75.0f);
    DIL_EXPECT_COMPARE(s->bHovered(), true);    // false
    drag(s, 50.0f, 25.0f);
    DIL_EXPECT_COMPARE(s->aHovered(), true);    // false
    DIL_EXPECT_COMPARE(s->bHovered(), false);
    up(s, 50.0f, 25.0f);
    DIL_EXPECT_COMPARE(s->aHovered(), true);
}

DIL_TEST(Pointer1111, a_finger_changes_no_hovering)
{
    using P = ui::Pointer1111Held;
    Screen<P> s(opts());
    s.frames(3);

    hover(s, 50.0f, 25.0f);
    DIL_EXPECT_COMPARE(s->aHovered(), true);
    // A finger down on `b` and up: the mouse is still over `a`.
    s.press(1, 50.0f, 75.0f);
    s.release(1, 50.0f, 75.0f);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->aHovered(), true);
    DIL_EXPECT_COMPARE(s->bHovered(), false);
}

DIL_TEST(Pointer1111, a_tap_handler_inside_a_mouse_area_taps)
{
    using P = ui::Pointer1111Tap;
    Screen<P> s(opts());
    s.frames(3);

    // the reference with a finger: both hear it (with a mouse it gives it to the
    // TapHandler alone). The area's grab of the press cancelled the tap.
    s.tap(50.0f, 40.0f);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->taps(), 1);     // 0
    DIL_EXPECT_COMPARE(s->clicks(), 1);
    // Beside the chip: the area alone.
    s.tap(150.0f, 40.0f);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->taps(), 1);
    DIL_EXPECT_COMPARE(s->clicks(), 2);
}

DIL_TEST(Pointer1111, a_popup_takes_what_lands_on_it)
{
    using P = ui::Pointer1111Popup;
    Screen<P> s(opts());
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_show(c); });
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), true);

    // On the popup, beside the area in it: nothing under it hears the click,
    // and it stays up.
    click(s, 200.0f, 120.0f);
    DIL_EXPECT_COMPARE(s->under(), 0);    // 1: the page was clicked through it
    DIL_EXPECT_COMPARE(s->up(), true);
    // On the area in it.
    click(s, 70.0f, 50.0f);
    DIL_EXPECT_COMPARE(s->inside(), 1);
    DIL_EXPECT_COMPARE(s->under(), 0);
    // A mouse over it is not over the page.
    hover(s, 10.0f, 10.0f);
    DIL_EXPECT_COMPARE(s->pageHovered(), true);
    hover(s, 200.0f, 120.0f);
    DIL_EXPECT_COMPARE(s->pageHovered(), false);   // true
    // Beside it: it closes, and the page hears the click (it is not modal).
    click(s, 10.0f, 10.0f);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), false);
    DIL_EXPECT_COMPARE(s->under(), 1);
}

DIL_TEST(Pointer1111, a_press_on_a_popup_is_not_outside_the_one_under_it)
{
    using P = ui::Pointer1111Popup;
    Screen<P> s(opts());
    s.frames(3);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_both(c); });
    s.advance(600);
    DIL_EXPECT_COMPARE(s->lowerUp(), true);
    // On the one on top: the one opened before it stays.
    click(s, 200.0f, 120.0f);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->lowerUp(), true);   // false
    DIL_EXPECT_COMPARE(s->up(), true);
    // On the one beneath: that is outside the one on top, which closes.
    click(s, 40.0f, 170.0f);
    s.advance(600);
    DIL_EXPECT_COMPARE(s->up(), false);
    DIL_EXPECT_COMPARE(s->lowerUp(), true);
    DIL_EXPECT_COMPARE(s->under(), 0);
}

DIL_TEST(Pointer1111, a_tap_handler_inside_another_ones_item_taps_too)
{
    using P = ui::Pointer1111Nested;
    Screen<P> s(opts());
    s.frames(3);
    s.tap(50.0f, 40.0f);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->inner(), 1);   // 0
    DIL_EXPECT_COMPARE(s->outer(), 1);
    s.tap(150.0f, 100.0f);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->inner(), 1);
    DIL_EXPECT_COMPARE(s->outer(), 2);
}
