// keyboard-test.dil driven through dil/test's DIL_TEST/
// EXPECT2 instead of keyboard-test.cpp's hand-rolled check()/near_abs(), but
// NOT through dil::test::Screen<T>: this suite resizes its own region every
// frame as the keyboard comes up and down (dil::screen::set_keyboard()), and
// Screen<T>'s viewport is fixed at construction (DIL Test's own deferred
// list: "a custom viewport per test"). A disclosed, real gap, not papered
// over -- so this keeps the original's raw dil::begin_region()/build()/end(),
// per test rather than per file, with its own Host (now/h) instead of the
// original's file-scope g_now/g_h, so the four scenarios do not share state.
//
//   .\tests\controls-core\keyboard-dtest.ps1
//
// The host is played by this file. What Android's bridge does when the keyboard
// comes up is: tell Screen how tall it is (dil::screen::set_keyboard) and lay the
// screen out in the room that is left -- a smaller region, here. Everything after
// that is the runtime's: the footer rides up, and an editor with focus asks what
// scrolls around it to show it (Item::reveal, answered by Flickable).
//
// Scale 1, so a dp is a px and the drag threshold is 8 px.
#include "keyboard-test.dil.h"
#include "theme.dil.h"

#include "dil/runtime/dil_flick.h"
#include "dil/runtime/dil_screen.h"

#include "dil/test/dil_test.h"

#include <math.h>

#include <string>

namespace {

const float kDt    = 1.0f / 60.0f;
const float kScale = 1.0f;
const float kW     = 400.0f;
const float kH     = 800.0f;

struct Host
{
    double now = 0.0;
    float  h   = kH;   // what the host lays out in: the display, less the keyboard
};

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

void near_abs(float got, float want, float tol, const std::string& what)
{
    char b[96];
    snprintf(b, sizeof b, ": got %.3f, want %.3f +/- %.3f", (double)got, (double)want, (double)tol);
    check(fabsf(got - want) <= tol, what + b);
}

template <class C>
void frame(Host& g, C& s)
{
    g.now += kDt;
    dil::set_frame_time(kDt, g.now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, kW, g.h }, kScale);
    s.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(Host& g, C& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(g, s);
}

// The keyboard comes up, or goes: the host's two jobs.
template <class C>
void keyboard(Host& g, C& s, float dp)
{
    dil::screen::set_keyboard(dp);
    g.h = kH - dp;
    frames(g, s, 1);
}

template <class C>
void press(Host& g, C& s, float x, float y, dil::PointerDevice dev = dil::PointerDevice::Touch)
{
    dil::input::press(1, x, y, g.now, dev);
    frames(g, s, 2);
}

template <class C>
void move(Host& g, C& s, float x, float y, dil::PointerDevice dev = dil::PointerDevice::Touch)
{
    dil::input::move(1, x, y, g.now, dev);
    frames(g, s, 1);
}

template <class C>
void release(Host& g, C& s, float x, float y, dil::PointerDevice dev = dil::PointerDevice::Touch)
{
    dil::input::release(1, x, y, g.now, dev);
    frames(g, s, 3);
}

template <class C>
void tap(Host& g, C& s, float x, float y)
{
    press(g, s, x, y);
    release(g, s, x, y);
}

dil::Vec2 at(const dil::Rect& r, float fx = 0.5f, float fy = 0.5f)
{
    return dil::Vec2(r.x + r.w * fx, r.y + r.h * fy);
}

bool inside(const dil::Rect& inner, const dil::Rect& outer)
{
    return inner.y >= outer.y - 0.5f && inner.y + inner.h <= outer.y + outer.h + 0.5f;
}

// A finger down on `from`, dragged `up` px, then lifted.
template <class C>
void drag_up(Host& g, C& s, dil::Vec2 from, float up)
{
    press(g, s, from.x, from.y);
    for (int i = 1; i <= 8; ++i)
        move(g, s, from.x, from.y - up * (float)i / 8.0f);
    release(g, s, from.x, from.y - up);
}

} // namespace

DIL_TEST(Keyboard, room)
{
    dil::screen::set_size(kW, kH);
    Host g;
    ui::KeyboardTest s;
    frames(g, s, 4);
    near_abs(s.kbHeight(), 0.0f, 0.01f, "no keyboard: keyboardHeight is 0");
    near_abs(s.room(), kH, 0.01f, "and the whole height is visible");

    keyboard(g, s, 300.0f);
    frames(g, s, 2);
    near_abs(s.kbHeight(), 300.0f, 0.01f, "keyboardHeight is what the host said");
    near_abs(s.room(), kH - 300.0f, 0.01f, "visibleHeight is what is above it");

    // The bar under the page follows the room there is.
    near_abs(s.foot().root().frame.y + s.foot().root().frame.h, kH - 300.0f, 0.5f,
             "the footer rides up with the keyboard");

    keyboard(g, s, 0.0f);
    frames(g, s, 2);
    near_abs(s.room(), kH, 0.01f, "the keyboard goes: the whole height again");
    near_abs(s.foot().root().frame.y + s.foot().root().frame.h, kH, 0.5f,
             "and the footer is back at the bottom");

    // A bar taller than the keyboard (the navigation bar it sits over) wins.
    dil::screen::set_insets(0.0f, 0.0f, 0.0f, 48.0f);
    keyboard(g, s, 20.0f);
    frames(g, s, 2);
    near_abs(s.room(), kH - 48.0f, 0.01f, "the larger of the bar and the keyboard is taken off");
    dil::screen::set_insets(0.0f, 0.0f, 0.0f, 0.0f);
    keyboard(g, s, 0.0f);
}

DIL_TEST(Keyboard, drag_vs_tap)
{
    dil::screen::set_size(kW, kH);
    Host g;
    ui::KeyboardTest s;
    frames(g, s, 6);
    dil::ScrollView& page = static_cast<dil::ScrollView&>(s.page());
    const dil::Rect  box  = s.top().root().frame;

    // Dragging the page from a field is scrolling: the keyboard must not
    // come up under a finger that only meant to move the list.
    drag_up(g, s, at(box), 120.0f);
    check(page.offset() > 60.0f, "a finger dragged from a field scrolls the page (offset " +
                                     std::to_string(page.offset()) + ")");
    check(!s.top().visualFocus(), "and does not give the field focus");
    page.set_offset(0.0f);
    frames(g, s, 3);

    // A tap does, anywhere in the box.
    const dil::Rect box2 = s.top().root().frame;
    tap(g, s, at(box2).x, at(box2).y);
    check(s.top().visualFocus(), "a tap on a field gives it focus");

    tap(g, s, at(s.foot().root().frame).x, at(s.foot().root().frame).y);
    check(s.foot().visualFocus() && !s.top().visualFocus(), "a tap on another moves it");

    const dil::Vec2 edge = at(box2, 0.02f, 0.5f);
    tap(g, s, edge.x, edge.y);
    check(s.top().visualFocus(), "a tap in the padding at the edge of the box does too");

    // A mouse acts on the press: a click that begins a selection has to have
    // the focus already.
    tap(g, s, at(s.foot().root().frame).x, at(s.foot().root().frame).y);
    press(g, s, at(box2).x, at(box2).y, dil::PointerDevice::Mouse);
    check(s.top().visualFocus(), "a mouse press focuses the field before the button is up");
    release(g, s, at(box2).x, at(box2).y, dil::PointerDevice::Mouse);

    // activeFocusOnPress: false keeps a press from focusing it.
    const dil::Rect shy = s.shy().root().frame;
    page.set_offset(page.max_offset());
    frames(g, s, 3);
    const dil::Rect shy2 = s.shy().root().frame;
    (void)shy;
    tap(g, s, at(shy2, 0.02f, 0.5f).x, at(shy2, 0.02f, 0.5f).y);
    check(!s.shy().visualFocus(), "activeFocusOnPress: false -- a tap at its edge does not focus it");
    tap(g, s, at(shy2).x, at(shy2).y);
    check(!s.shy().visualFocus(), "nor does a tap in its middle");
}

DIL_TEST(Keyboard, scrolls_the_typed_field_into_view)
{
    dil::screen::set_size(kW, kH);
    Host g;
    ui::KeyboardTest s;
    frames(g, s, 6);
    dil::ScrollView& page = static_cast<dil::ScrollView&>(s.page());

    // Far enough down that `low` sits at the bottom of the page as it is.
    page.set_offset(page.max_offset());
    frames(g, s, 3);
    const dil::Rect vp0 = page.viewport();
    {
        const dil::Rect f = s.low().root().frame;
        const float     dy = f.y + f.h - (vp0.y + vp0.h) + 24.0f;
        page.set_offset(page.offset() + dy);
        frames(g, s, 3);
    }
    const dil::Rect low0 = s.low().root().frame;
    check(inside(low0, vp0), "the field is on the page to begin with");

    tap(g, s, at(low0).x, at(low0).y);
    check(s.low().visualFocus(), "and is tapped");
    const float before = page.offset();

    keyboard(g, s, 300.0f);
    frames(g, s, 40);
    const dil::Rect vp1 = page.viewport();
    const dil::Rect low1 = s.low().root().frame;
    check(vp1.h < vp0.h - 250.0f, "the page has less room: " + std::to_string(vp1.h) + " of " +
                                      std::to_string(vp0.h));
    check(low0.y + low0.h - vp0.y > vp1.h, "which the field, where it was, would be under");
    check(inside(low1, vp1), "but the page has scrolled to show it (field " + std::to_string(low1.y) +
                                 ".." + std::to_string(low1.y + low1.h) + " in " +
                                 std::to_string(vp1.y) + ".." + std::to_string(vp1.y + vp1.h) + ")");
    check(page.offset() != before || low1.y + low1.h <= vp1.y + vp1.h, "by scrolling, not by luck");

    // It stays there: not scrolled around again once it has been shown.
    const float settled = page.offset();
    frames(g, s, 60);
    near_abs(page.offset(), settled, 0.5f, "and stays where it is put");

    // The keyboard goes; the field is still on the page.
    keyboard(g, s, 0.0f);
    frames(g, s, 40);
    check(inside(s.low().root().frame, page.viewport()), "with the keyboard away it is still in view");
}

DIL_TEST(Keyboard, untouched_editor_stays_put)
{
    dil::screen::set_size(kW, kH);
    Host g;
    ui::KeyboardTest s;
    frames(g, s, 6);
    dil::ScrollView& page = static_cast<dil::ScrollView&>(s.page());
    // Half way down whatever this style's page is long enough for.
    const float mid = page.max_offset() * 0.5f;
    check(mid > 40.0f, "the page is long enough to stand half way down");
    page.set_offset(mid);
    frames(g, s, 3);

    keyboard(g, s, 300.0f);
    frames(g, s, 40);
    near_abs(page.offset(), mid, 0.5f, "no focus: the keyboard does not move the page");
    keyboard(g, s, 0.0f);
    frames(g, s, 4);

    // The footer field is not in the page, so focusing it moves nothing in it.
    const dil::Rect f = s.foot().root().frame;
    tap(g, s, at(f).x, at(f).y);
    check(s.foot().visualFocus(), "the footer field takes a tap");
    keyboard(g, s, 300.0f);
    frames(g, s, 40);
    near_abs(page.offset(), mid, 0.5f, "a field outside the page leaves the page alone");
    const dil::Rect f2 = s.foot().root().frame;
    near_abs(f2.y + f2.h, kH - 300.0f, 0.5f, "and is above the keyboard");
    keyboard(g, s, 0.0f);
}
