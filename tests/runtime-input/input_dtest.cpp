// Checks v6's input routing without a screen, ported onto dil/test (DIL Test
// stage T6): presses, drags and wheels pushed as a host pushes them, routed
// through small trees, and what each handler did compared with the rules.
// Same checks as input-test.cpp, each now its own registered DIL_TEST instead
// of a line in one hand-rolled tally.
//
//   tests\runtime-input\input-dtest.ps1
//
// Everything is in px at scale 1, so the drag threshold is 8 px, and a frame is
// a sixtieth of a second on a clock the test owns.
#include "dil/test/dil_test.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_fling.h"
#include "dil/runtime/dil_mnemonic.h"

#include <math.h>
#include <stdio.h>

#include <memory>
#include <string>
#include <vector>

namespace {

void check(bool ok, const char* what) { EXPECT2(ok, what); }

void check_rect(const dil::Item& it, float x, float y, float w, float h, const char* what)
{
    const dil::Rect& f = it.frame;
    char msg[192];
    snprintf(msg, sizeof(msg), "%s: got %.2f,%.2f %.2fx%.2f, want %.2f,%.2f %.2fx%.2f", what,
             (double)f.x, (double)f.y, (double)f.w, (double)f.h, (double)x, (double)y, (double)w, (double)h);
    EXPECT2(fabsf(f.x - x) < 0.01f && fabsf(f.y - y) < 0.01f && fabsf(f.w - w) < 0.01f && fabsf(f.h - h) < 0.01f,
            msg);
}

void check_near(float got, float want, const char* what)
{
    char msg[128];
    snprintf(msg, sizeof(msg), "%s: got %.2f, want %.2f", what, (double)got, (double)want);
    EXPECT2(fabsf(got - want) < 0.01f, msg);
}

// A box of a fixed size, like `Rectangle { width: w; height: h }`.
void fixed(dil::Item& it, float w, float h)
{
    it.w_mode = dil::SizeMode::Affine;
    it.w_frac = 0.0f;
    it.w_off  = w;
    it.h_mode = dil::SizeMode::Affine;
    it.h_frac = 0.0f;
    it.h_off  = h;
}

void lay_out(dil::Item& root, const dil::Ctx& c, dil::Rect r)
{
    // A tree built by hand here writes fields straight, with no generated code
    // to mark what it changed (dil::relayout()): lay all of it out, as a
    // screen's layout did before it measured only what changed.
    dil::relayout_all();
    dil::Constraints con;
    con.max_w = r.w;
    con.max_h = r.h;
    root.measure(c, con);
    root.resolve_mirror(false, false);
    root.arrange(c, r);
}

std::vector<int> g_log;

void on_tap(void* ctx)
{
    g_log.push_back(*static_cast<int*>(ctx));
}

// A rectangle that logs its taps: what `Rectangle { onClicked: ... }` compiles to.
struct Tappable
{
    dil::Rectangle  rect;
    dil::TapHandler tap;
    int             id = 0;

    Tappable(int i, float w, float h)
    {
        id = i;
        fixed(rect, w, h);
        tap.on_tapped    = &on_tap;
        tap.tap_ctx      = &id;
        tap.accept_press = true;
        tap.attach(rect);
    }
};

// The host and the frame loop, as a component's build() sees them.
struct World
{
    dil::Ctx c;

    World()
    {
        c.scale = 1.0f;
        c.px    = 1.0f;
        c.dt    = 1.0f / 60.0f;
        dil::input::reset();
    }

    // What was pushed is routed through `root`, then everything ticks.
    void frame(dil::Item& root)
    {
        c.time += c.dt;
        dil::input::begin_frame(c);
        dil::route_input(c, root);
        root.tick(c);
        dil::input::end_frame();
    }

    void idle(dil::Item& root, int frames)
    {
        for (int i = 0; i < frames; ++i)
            frame(root);
    }

    void press(dil::Item& root, float x, float y, int id = 1)
    {
        dil::input::press(id, x, y, c.time);
        frame(root);
    }

    void move(dil::Item& root, float x, float y, int id = 1)
    {
        dil::input::move(id, x, y, c.time);
        frame(root);
    }

    void release(dil::Item& root, float x, float y, int id = 1)
    {
        dil::input::release(id, x, y, c.time);
        frame(root);
    }

    void tap(dil::Item& root, float x, float y, int id = 1)
    {
        press(root, x, y, id);
        release(root, x, y, id);
    }

    void hover(dil::Item& root, float x, float y)
    {
        dil::input::hover(x, y, c.time);
        frame(root);
    }

    void leave(dil::Item& root)
    {
        dil::input::leave(c.time);
        frame(root);
    }

    void wheel(dil::Item& root, float x, float y, float dy)
    {
        dil::input::wheel(x, y, 0.0f, dy, c.time);
        frame(root);
    }

    // A key down or up, routed in a frame of its own; the key's serial, which
    // key_results() reports it by.
    uint32_t key_down(dil::Item& root, int code, int mods = 0, const char* text = nullptr,
                      bool repeat = false)
    {
        const uint32_t s = dil::input::key(true, code, mods, text, repeat, c.time);
        frame(root);
        return s;
    }

    uint32_t key_up(dil::Item& root, int code, int mods = 0)
    {
        const uint32_t s = dil::input::key(false, code, mods, nullptr, false, c.time);
        frame(root);
        return s;
    }

    void key(dil::Item& root, int code, int mods = 0)
    {
        key_down(root, code, mods);
        key_up(root, code, mods);
    }

    // A straight drag in `steps` moves, a frame apart. The point stays down.
    void drag(dil::Item& root, float x0, float y0, float x1, float y1, int steps, int id = 1)
    {
        press(root, x0, y0, id);
        for (int i = 1; i <= steps; ++i)
        {
            const float u = (float)i / (float)steps;
            move(root, x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, id);
        }
    }
};

//-----------------------------------------------------------------------------
// Taps, z and enabled
//-----------------------------------------------------------------------------

DIL_TEST(Input, overlap)
{
    World w;
    dil::ItemContainer item;
    fixed(item, 100, 100);
    Tappable back(1, 80, 80), front(2, 80, 80);
    front.rect.x = 20;
    front.rect.y = 20;
    item.add(&back.rect);
    item.add(&front.rect);
    lay_out(item, w.c, dil::Rect{ 0, 0, 100, 100 });

    g_log.clear();
    w.tap(item, 50, 50);
    check(g_log == std::vector<int>({ 2 }), "overlapping: the one on top takes the tap");

    g_log.clear();
    w.tap(item, 10, 10);
    check(g_log == std::vector<int>({ 1 }), "where only the back one is, it takes it");

    back.rect.z = 1;
    g_log.clear();
    w.tap(item, 50, 50);
    check(g_log == std::vector<int>({ 1 }), "a higher z is on top, whatever the order");
    back.rect.z = 0;

    front.rect.enabled = false;
    g_log.clear();
    w.tap(item, 50, 50);
    check(g_log == std::vector<int>({ 1 }), "a disabled item lets the tap through to what is beneath");
    check(!front.rect.effective_enabled(), "...and reads as disabled");
    front.rect.enabled = true;

    item.enabled = false;
    g_log.clear();
    w.tap(item, 50, 50);
    check(g_log.empty(), "inside a disabled item nothing hears a tap");
    check(front.rect.enabled && !front.rect.effective_enabled(),
          "a child of a disabled item reads as disabled, its own `enabled` still true");
    item.enabled = true;

    // the own TapHandler grabs passively and lets the press through, so
    // stacked ones all tap. onClicked accepts the press, so only the top one does.
    front.tap.accept_press = false;
    g_log.clear();
    w.tap(item, 50, 50);
    check(g_log == std::vector<int>({ 2, 1 }),
          "a handler that does not accept the press lets the one beneath tap too, top first");
    front.tap.accept_press = true;

    item.visible = false;
    g_log.clear();
    w.tap(item, 50, 50);
    check(g_log.empty(), "nothing hidden hears a tap");
}

DIL_TEST(Input, tap_rules)
{
    World w;
    Tappable t(1, 40, 40);
    lay_out(t.rect, w.c, dil::Rect{ 0, 0, 40, 40 });

    g_log.clear();
    w.drag(t.rect, 20, 20, 32, 20, 3);
    w.release(t.rect, 32, 20);
    check(g_log.empty(), "a press that travels past the drag threshold is not a tap");

    g_log.clear();
    w.drag(t.rect, 20, 20, 26, 20, 3);
    w.release(t.rect, 26, 20);
    check(g_log == std::vector<int>({ 1 }), "one that stays inside the threshold is");

    g_log.clear();
    w.drag(t.rect, 36, 36, 42, 36, 2);
    w.release(t.rect, 42, 36);
    check(g_log.empty(), "a tap has to lift inside its item");

    g_log.clear();
    w.press(t.rect, 20, 20);
    check(t.tap.pressed(), "pressed while the finger is down");
    dil::input::cancel(w.c.time);
    w.frame(t.rect);
    w.release(t.rect, 20, 20);
    check(g_log.empty(), "a cancel ends the tap");
    check(!t.tap.pressed(), "...and it is no longer pressed");

    // Two fingers on two items at once.
    dil::ItemContainer row;
    fixed(row, 100, 40);
    Tappable a(1, 40, 40), b(2, 40, 40);
    b.rect.x = 60;
    row.add(&a.rect);
    row.add(&b.rect);
    lay_out(row, w.c, dil::Rect{ 0, 0, 100, 40 });

    g_log.clear();
    w.press(row, 20, 20, 1);
    w.press(row, 80, 20, 2);
    check(a.tap.pressed() && b.tap.pressed(), "two fingers press two items at once");
    w.release(row, 80, 20, 2);
    w.release(row, 20, 20, 1);
    check(g_log == std::vector<int>({ 2, 1 }), "each lifts as a tap of its own");
}

DIL_TEST(Input, destroyed_while_held)
{
    World w;
    dil::Rectangle r;
    fixed(r, 40, 40);
    lay_out(r, w.c, dil::Rect{ 0, 0, 40, 40 });
    {
        dil::TapHandler t;
        t.attach(r);
        w.press(r, 10, 10);
        check(t.pressed(), "a handler holding a point");
    }
    check(r.handlers == nullptr, "a handler that is destroyed takes itself off its item");
    w.release(r, 10, 10);
    check(true, "and the release after it went reaches nothing");
}

//-----------------------------------------------------------------------------
// ScrollViews
//-----------------------------------------------------------------------------

// An outer vertical ScrollView 100 x 100 holding a 50 px band, an inner
// vertical ScrollView 60 tall over ten 30 px rows, and a 300 px band: the
// outer content is 410 tall and the inner 300.
struct Nested
{
    dil::ScrollView     outer;
    dil::VerticalLayout outer_col;
    dil::Rectangle      top_band;
    dil::ScrollView     inner;
    dil::VerticalLayout inner_col;
    dil::Rectangle      bottom_band;
    std::vector<std::unique_ptr<Tappable>> rows;

    Nested()
    {
        fixed(outer, 100, 100);
        fixed(top_band, 100, 50);
        fixed(inner, 100, 60);
        fixed(bottom_band, 100, 300);
        outer.add(&outer_col);
        outer_col.add(&top_band);
        outer_col.add(&inner);
        outer_col.add(&bottom_band);
        inner.add(&inner_col);
        for (int i = 0; i < 10; ++i)
        {
            rows.push_back(std::unique_ptr<Tappable>(new Tappable(100 + i, 100, 30)));
            inner_col.add(&rows.back()->rect);
        }
    }

    void settle(World& w)
    {
        lay_out(outer, w.c, dil::Rect{ 0, 0, 100, 100 });
        w.frame(outer);
    }

    void scroll_to(World& w, float o, float i)
    {
        outer.set_offset(o);
        inner.set_offset(i);
        w.frame(outer);
    }
};

DIL_TEST(Input, nested)
{
    World  w;
    Nested n;
    n.settle(w);
    check_near(n.inner.frame.y, 50, "the inner list starts under the band");
    check_near(n.outer.content_size().h, 410, "the outer content");
    check_near(n.inner.content_size().h, 300, "the inner content");

    // Up inside the inner list, 40 px in 5 px steps: the threshold is passed at
    // 10 px, and from there the content follows the finger, 30 px.
    g_log.clear();
    w.drag(n.outer, 50, 90, 50, 50, 8);
    check_near(n.inner.offset(), 30, "a drag inside the inner list moves it");
    check_near(n.outer.offset(), 0, "...and not the outer one");
    w.idle(n.outer, 10);
    w.release(n.outer, 50, 50);
    check(g_log.empty(), "the row the drag started on does not tap");
    check_near(n.inner.offset(), 30, "a finger that rested before lifting throws nothing");

    // With the inner list at its start, a drag down is still the inner one's by
    // default: an elastic view keeps the drag and bounces, as the does (a
    // zoomed graph on a SwipeView page must not turn the page).
    n.scroll_to(w, 50, 0);
    check_near(n.inner.frame.y, 0, "scrolled by 50, the inner list is at the top of the view");
    w.drag(n.outer, 50, 20, 50, 60, 8);
    check_near(n.outer.offset(), 50, "by default the outer list keeps still");
    check(n.inner.offset() < 0.0f, "...and the inner one is pulled past its start");
    w.release(n.outer, 50, 60);
    w.idle(n.outer, 120);
    check_near(n.inner.offset(), 0, "...and springs back");

    // A view that hands off (Flickable::nested_hand_off, what a TextArea's text
    // does) gives a drag towards the end it is at to the outer one.
    n.inner.nested_hand_off = true;
    n.scroll_to(w, 50, 0);
    w.drag(n.outer, 50, 20, 50, 60, 8);
    check_near(n.outer.offset(), 20, "a drag towards the end the inner list is at moves the outer one");
    check_near(n.inner.offset(), 0, "...and the inner one keeps still");
    w.idle(n.outer, 10);
    w.release(n.outer, 50, 60);

    // From there, a drag the other way is the inner list's again.
    check_near(n.inner.frame.y, 30, "the inner list, 20 px from the top");
    w.drag(n.outer, 50, 60, 50, 40, 4);
    check_near(n.inner.offset(), 10, "a drag away from that end is the inner list's");
    check_near(n.outer.offset(), 20, "...and the outer list keeps still");
    w.idle(n.outer, 10);
    w.release(n.outer, 50, 40);

    // A tap without a drag is the row's.
    n.scroll_to(w, 0, 0);
    g_log.clear();
    w.tap(n.outer, 50, 65);
    check(g_log == std::vector<int>({ 100 }), "a tap inside the inner list reaches its row");

    // A wheel moves what is under it, and what holds that once it is at its end.
    dil::input::wheel(50, 80, 0, -1, w.c.time);
    w.frame(n.outer);
    check_near(n.inner.offset(), 9, "a notch towards the user scrolls the inner list by 15% of its height");
    check_near(n.outer.offset(), 0, "...and nothing else");
    n.scroll_to(w, 0, 1000);
    check_near(n.inner.offset(), 240, "an offset past the end is held at the end");
    dil::input::wheel(50, 80, 0, -1, w.c.time);
    w.frame(n.outer);
    check_near(n.inner.offset(), 240, "at its end the inner list takes no more of the wheel");
    check_near(n.outer.offset(), 15, "...and the outer list scrolls instead");

    // A flick coasts. A finger on the coasting list stops it, and taps nothing.
    n.scroll_to(w, 0, 0);
    g_log.clear();
    w.drag(n.outer, 50, 95, 50, 55, 4);
    w.release(n.outer, 50, 55);
    const float thrown = n.inner.offset();
    check(thrown > 30.5f, "lifted at once, the list is thrown");
    w.frame(n.outer);
    const float coasting = n.inner.offset();
    check(coasting > thrown, "...and coasts");
    w.press(n.outer, 50, 70);
    check_near(n.inner.offset(), coasting, "a finger on it stops it where it is");
    w.idle(n.outer, 3);
    check_near(n.inner.offset(), coasting, "...and it stays stopped");
    w.release(n.outer, 50, 70);
    check(g_log.empty(), "the finger that stopped it taps no row");
}

DIL_TEST(Input, cross_axis)
{
    World w;
    dil::ScrollView       outer;
    dil::VerticalLayout   col;
    dil::ScrollView       strip;
    dil::HorizontalLayout row;
    dil::Rectangle        band;
    std::vector<std::unique_ptr<Tappable>> cells;

    fixed(outer, 100, 100);
    outer.add(&col);
    strip.axis = dil::Axis::Horizontal;
    fixed(strip, 100, 50);
    col.add(&strip);
    fixed(band, 100, 300);
    col.add(&band);
    strip.add(&row);
    for (int i = 0; i < 10; ++i)
    {
        cells.push_back(std::unique_ptr<Tappable>(new Tappable(i, 40, 50)));
        row.add(&cells.back()->rect);
    }
    lay_out(outer, w.c, dil::Rect{ 0, 0, 100, 100 });
    w.frame(outer);
    check_near(strip.content_size().w, 400, "a strip of ten 40 px cells");

    w.drag(outer, 50, 40, 50, 10, 6);
    check_near(outer.offset(), 20, "a vertical drag across a horizontal strip scrolls the outer list");
    check_near(strip.offset(), 0, "...and not the strip");
    w.idle(outer, 10);
    w.release(outer, 50, 10);

    outer.set_offset(0);
    w.frame(outer);
    w.drag(outer, 80, 25, 40, 25, 8);
    check_near(strip.offset(), 30, "a horizontal drag scrolls the strip");
    check_near(outer.offset(), 0, "...and not the outer list");
    w.idle(outer, 10);
    w.release(outer, 40, 25);
}

// Takes a press for itself, as a MouseArea does, and lets go of it only when
// told to approve.
class Hog : public dil::PointerHandler
{
public:
    bool approve  = false;
    int  canceled = 0;

    Hog() : PointerHandler(Kind::MouseArea) { item_like = true; }

    void handle_press(const dil::Ctx& c, dil::EventPoint& p) override { grab_exclusive(c, p); }
    void handle_cancel(const dil::Ctx&, dil::EventPoint&) override { ++canceled; }
    bool approves_takeover(const dil::PointerHandler&) const override { return approve; }
};

DIL_TEST(Input, permissions)
{
    World  w;
    Nested n;
    Hog    hog;
    hog.attach(n.rows[0]->rect);
    n.settle(w);

    g_log.clear();
    w.drag(n.outer, 50, 65, 50, 25, 8);
    check_near(n.inner.offset(), 0, "a grab that refuses to be taken keeps the drag from the list");
    check(hog.canceled == 0, "...and is not canceled");
    w.release(n.outer, 50, 25);
    check(g_log.empty(), "the row's tap was canceled when the press was grabbed");

    hog.approve = true;
    w.drag(n.outer, 50, 65, 50, 25, 8);
    check_near(n.inner.offset(), 30, "one that approves loses the drag past the threshold");
    check(hog.canceled == 1, "...and is canceled once");
    w.idle(n.outer, 10);
    w.release(n.outer, 50, 25);
}

//-----------------------------------------------------------------------------
// The handlers a screen writes
//-----------------------------------------------------------------------------

int g_taps = 0, g_doubles = 0, g_longs = 0, g_pressed_changes = 0;

void count_taps(void*)    { ++g_taps; }
void count_doubles(void*) { ++g_doubles; }
void count_longs(void*)   { ++g_longs; }
void count_pressed(void*) { ++g_pressed_changes; }

void reset_counts()
{
    g_taps = g_doubles = g_longs = g_pressed_changes = 0;
}

DIL_TEST(Input, tap_handler)
{
    World          w;
    dil::Rectangle box;
    fixed(box, 80, 80);
    dil::TapHandler tap;
    tap.on_tapped            = &count_taps;
    tap.on_double_tapped     = &count_doubles;
    tap.on_long_pressed      = &count_longs;
    tap.on_pressed_changed   = &count_pressed;
    tap.long_press_threshold = 100.0f;   // ms: six frames
    tap.attach(box);
    lay_out(box, w.c, dil::Rect{ 0, 0, 80, 80 });

    reset_counts();
    w.tap(box, 40, 40);
    check(g_taps == 1 && tap.tap_count() == 1, "a tap");
    check(g_pressed_changes == 2, "pressed went true, then false again");

    // Two taps in a row, near each other: the second is a double.
    w.tap(box, 41, 40);
    check(g_taps == 2 && g_doubles == 1 && tap.tap_count() == 2,
          "two quick taps are a double tap");

    reset_counts();
    w.tap(box, 10, 10);
    w.tap(box, 70, 70);
    check(g_taps == 2 && g_doubles == 0, "two taps far apart are two single ones");

    // Held past the threshold.
    reset_counts();
    w.press(box, 40, 40);
    w.idle(box, 4);
    check(g_longs == 0, "not a long press yet");
    w.idle(box, 6);
    check(g_longs == 1, "a long press once the threshold passes");
    check(tap.time_held() > 0.1f, "timeHeld counts while it is held");
    w.idle(box, 20);
    check(g_longs == 1, "a long press fires once");
    w.release(box, 40, 40);
    check(g_taps == 0, "a long press is not a tap on release, as the TapHandler (review 2026-11-02g)");
    check_near(tap.time_held(), 0, "timeHeld is nothing once it is let go");

    // WithinBounds keeps the point until it leaves the item.
    reset_counts();
    tap.policy = dil::TapHandler::Policy::WithinBounds;
    w.drag(box, 40, 40, 70, 40, 4);
    w.release(box, 70, 40);
    check(g_taps == 1, "WithinBounds: dragging inside still taps");

    reset_counts();
    w.drag(box, 40, 40, 120, 40, 4);
    w.release(box, 120, 40);
    check(g_taps == 0, "WithinBounds: leaving the item does not");

    tap.policy = dil::TapHandler::Policy::DragThreshold;
    reset_counts();
    w.drag(box, 40, 40, 70, 40, 4);
    w.release(box, 70, 40);
    check(g_taps == 0, "DragThreshold: a drag is not a tap");
}

DIL_TEST(Input, drag_handler)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 200, 200);
    dil::Rectangle chip;
    fixed(chip, 60, 60);
    chip.x = 20;
    chip.y = 20;
    page.add(&chip);
    dil::DragHandler drag;
    drag.attach(chip);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 200 });

    check(!drag.active(), "nothing dragged yet");
    w.press(page, 40, 40);
    w.move(page, 45, 40);
    check(!drag.active(), "inside the threshold it is not a drag");
    w.move(page, 60, 40);
    check(drag.active(), "past the threshold it is");
    check_near(drag.active_translation_x(), 0, "the drag counts from where it started moving");
    w.move(page, 80, 50);
    check_near(drag.active_translation_x(), 20, "and follows the finger");
    check_near(drag.active_translation_y(), 10, "on both axes");
    check_near(drag.centroid_x(), 60, "the centroid is where the finger is, in the chip's own px (the centroid.position)");
    check_near(drag.scene_centroid_x(), 80, "and the window's (centroid.scenePosition)");
    w.release(page, 80, 50);
    check(!drag.active(), "letting go ends it");
    check_near(drag.translation_x(), 20, "what it moved is kept");
    check_near(drag.active_translation_x(), 0, "and the active translation is nothing");

    // 15 px of the second drag's 30 are what it moved: the first 15 were spent
    // reaching the threshold, which is where it starts counting.
    w.drag(page, 40, 40, 70, 40, 4);
    w.release(page, 70, 40);
    check_near(drag.translation_x(), 35, "a second drag adds to the first");

    drag.y_axis = false;
    w.drag(page, 40, 40, 40, 90, 6);
    check(!drag.active(), "a vertical drag never starts a horizontal-only handler");
    w.release(page, 40, 90);
}

DIL_TEST(Input, drag_against_scroll)
{
    World  w;
    Nested n;
    dil::DragHandler drag;
    drag.attach(n.rows[0]->rect);
    n.settle(w);

    // Down the list, from a row that can be dragged: both are watching, and the
    // list is the one that moves, because a drag along it is what it is for.
    w.drag(n.outer, 50, 65, 50, 25, 8);
    check_near(n.inner.offset(), 30, "the list scrolled");
    check(!drag.active(), "so the handler did not start");
    w.idle(n.outer, 10);
    w.release(n.outer, 50, 25);

    // Across it, where the list cannot go: the handler takes it. Back to the
    // top first, or the row under the finger is a different one.
    n.scroll_to(w, 0, 0);
    w.drag(n.outer, 50, 65, 90, 65, 8);
    check(drag.active(), "a drag across the list is the handler's");
    check_near(drag.active_translation_x(), 30, "and it follows the finger");
    w.release(n.outer, 90, 65);
}

DIL_TEST(Input, pinch_handler)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 200, 200);
    dil::PinchHandler pinch;
    pinch.minimum_scale = 0.5f;
    pinch.maximum_scale = 3.0f;
    pinch.attach(page);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 200 });

    w.press(page, 80, 100, 1);
    check(!pinch.active(), "one finger is not a pinch");
    w.press(page, 120, 100, 2);
    check(pinch.active(), "two are");
    check_near(pinch.scale(), 1, "and it starts at 1");
    check(pinch.point_count() == 2, "with two points");

    // Twice as far apart, about the same middle.
    w.move(page, 60, 100, 1);
    w.move(page, 140, 100, 2);
    check_near(pinch.active_scale(), 2, "twice as far apart is twice the scale");
    check_near(pinch.centroid_x(), 100, "the centroid is between the fingers");

    // A quarter turn.
    w.move(page, 100, 60, 1);
    w.move(page, 100, 140, 2);
    check_near(pinch.active_rotation(), 90, "turning them is a rotation");
    check_near(pinch.scale(), 2, "without changing the scale");

    w.release(page, 100, 60, 1);
    check(!pinch.active(), "one finger up ends it");
    check_near(pinch.scale(), 2, "and what it came to is kept");
    w.release(page, 100, 140, 2);

    // A second pinch multiplies what the first left, and the maximum holds it.
    w.press(page, 80, 100, 3);
    w.press(page, 120, 100, 4);
    w.move(page, 40, 100, 3);
    w.move(page, 160, 100, 4);
    check_near(pinch.scale(), 3, "the maximum scale holds the whole gesture");
    w.release(page, 40, 100, 3);
    w.release(page, 160, 100, 4);
}

// Fingers turned together past half a turn: the rotation goes on past 180 as
// the sums it event by event. Measured from where the fingers started, it
// wrapped -- three unevenly spaced fingers read 170, then -60, then -170, and
// the target snapped round (review 2026-11-02b).
DIL_TEST(Input, pinch_turns_past_half_a_turn)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 200, 200);
    dil::PinchHandler pinch;
    pinch.minimum_point_count = 3;
    pinch.maximum_point_count = 3;
    pinch.attach(page);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 200 });

    const float base[3] = { 0.0f, 100.0f, 230.0f };
    auto at = [&](int i, float turn, float& x, float& y) {
        const float a = (base[i] + turn) * 3.14159265f / 180.0f;
        x = 100.0f + 50.0f * cosf(a);
        y = 100.0f + 50.0f * sinf(a);
    };
    for (int i = 0; i < 3; ++i)
    {
        float x, y;
        at(i, 0.0f, x, y);
        w.press(page, x, y, i + 1);
    }
    check(pinch.active(), "three fingers pinch");
    float last = 0.0f, worst = 0.0f;
    for (int step = 1; step <= 25; ++step)
    {
        for (int i = 0; i < 3; ++i)
        {
            float x, y;
            at(i, 10.0f * (float)step, x, y);
            dil::input::move(i + 1, x, y, w.c.time);
        }
        w.frame(page);
        worst = fmaxf(worst, fabsf(pinch.active_rotation() - last));
        last  = pinch.active_rotation();
    }
    check_near(pinch.active_rotation(), 250, "a turn of 250 degrees reads 250");
    check(worst < 10.5f, "no ten-degree step jumps");

    // Back the other way, past zero: it comes down as it went up.
    for (int step = 24; step >= -5; --step)
    {
        for (int i = 0; i < 3; ++i)
        {
            float x, y;
            at(i, 10.0f * (float)step, x, y);
            dil::input::move(i + 1, x, y, w.c.time);
        }
        w.frame(page);
    }
    check_near(pinch.active_rotation(), -50, "and back to -50");
    for (int i = 0; i < 3; ++i)
        w.release(page, 0, 0, i + 1);
}

// `invertible: false` turns back only a wheel the system inverted (the reference's
// an inverted event); a plain notch reads +15 either way. It read -15.
DIL_TEST(Input, wheel_handler_invertible)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 200, 200);
    dil::WheelHandler plain, fixed_dir;
    fixed_dir.invertible = false;
    plain.accepts        = false;   // both hear it
    fixed_dir.accepts    = false;
    plain.attach(page);
    fixed_dir.attach(page);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 200 });

    w.wheel(page, 100, 100, 1.0f);
    check_near(plain.rotation(), 15, "a notch away is +15");
    check_near(fixed_dir.rotation(), 15, "and +15 with invertible: false");
    w.wheel(page, 100, 100, -2.0f);
    check_near(fixed_dir.rotation(), -15, "two back is -30 more");
}

// Registered here, right after pinch_handler, to match input-test.cpp's own
// main() call order exactly rather than this file's section layout -- purely
// for fidelity to the original run sequence; it turned out to make no
// difference to any check (see flickable_overshoot/flickable_throw below).
DIL_TEST(Input, pinch_in_scroll)
{
    World               w;
    dil::ScrollView     list;
    dil::VerticalLayout col;
    dil::Rectangle      box;
    dil::Rectangle      tail;
    fixed(list, 200, 200);
    fixed(box, 200, 100);
    fixed(tail, 200, 400);
    list.add(&col);
    col.add(&box);
    col.add(&tail);
    dil::PinchHandler pinch;
    pinch.attach(box);
    lay_out(list, w.c, dil::Rect{ 0, 0, 200, 200 });
    w.frame(list);

    // Two fingers down, then apart and up, well past the drag threshold.
    w.press(list, 90, 50, 1);
    w.press(list, 110, 50, 2);
    w.move(list, 60, 30, 1);
    w.move(list, 140, 30, 2);
    w.move(list, 40, 20, 1);
    w.move(list, 160, 20, 2);
    check(pinch.active(), "a pinch inside a list is a pinch");
    check_near(pinch.active_scale(), 6, "and follows the fingers");
    check_near(list.offset(), 0, "and the list does not scroll under it");
    w.release(list, 40, 20, 1);
    w.release(list, 160, 20, 2);

    // One finger afterwards scrolls as it always did.
    w.drag(list, 100, 150, 100, 110, 8);
    check_near(list.offset(), 30, "a single finger still scrolls the list");
    w.idle(list, 10);
    w.release(list, 100, 110);
}

// The second finger landing after the first has started to scroll: the pinch
// takes the scroll's finger, as Flickable lets it, and the content stops
// following it. And a finger a preventStealing MouseArea holds is not given up,
// so the pinch stays inactive rather than zooming while the area drags.
DIL_TEST(Input, pinch_after_scroll_started)
{
    World               w;
    dil::ScrollView     list;
    dil::VerticalLayout col;
    dil::Rectangle      box;
    dil::Rectangle      tail;
    fixed(list, 200, 200);
    fixed(box, 200, 100);
    fixed(tail, 200, 400);
    list.add(&col);
    col.add(&box);
    col.add(&tail);
    dil::PinchHandler pinch;
    pinch.attach(box);
    lay_out(list, w.c, dil::Rect{ 0, 0, 200, 200 });
    w.frame(list);

    w.press(list, 100, 90, 1);
    w.move(list, 100, 70, 1);
    w.move(list, 100, 60, 1);
    const float scrolled = list.offset();
    check(scrolled > 0.0f, "one finger has started to scroll the list");
    w.press(list, 100, 20, 2);
    check(pinch.active(), "a second finger then is a pinch all the same");
    w.move(list, 100, 30, 1);
    w.move(list, 100, 0, 2);
    check_near(list.offset(), scrolled, "and the list stops following the first finger");
    w.release(list, 100, 30, 1);
    w.release(list, 100, 0, 2);
    check(!pinch.active(), "both up, it is over");
    w.idle(list, 40);

    World           w2;
    dil::Rectangle  page;
    dil::MouseArea  area;
    fixed(page, 200, 200);
    fixed(area, 200, 200);
    page.add(&area);
    dil::PinchHandler held;
    held.attach(page);
    lay_out(page, w2.c, dil::Rect{ 0, 0, 200, 200 });
    w2.frame(page);
    area.prevent_stealing = true;
    w2.press(page, 100, 100, 1);
    w2.press(page, 120, 100, 2);
    w2.move(page, 80, 100, 1);
    w2.move(page, 160, 100, 2);
    check(!held.active(), "a finger held with preventStealing keeps the pinch off");
    check(area.pressed(), "and the area keeps its press");
    w2.release(page, 80, 100, 1);
    w2.release(page, 160, 100, 2);
}

// Probe: MouseArea's drag.target. Past the threshold the
// target follows the finger along its axis, within its bounds.
DIL_TEST(Input, mouse_area_drag)
{
    World              w;
    dil::ItemContainer page;
    dil::Rectangle     knob;
    dil::MouseArea     area;
    fixed(page, 300, 100);
    fixed(knob, 20, 20);
    fixed(area, 20, 20);
    page.add(&knob);
    knob.add(&area);
    area.drag_target = &knob;
    area.drag_axis   = 1;   // Drag.XAxis
    area.drag_min_x  = 0.0f;
    area.drag_max_x  = 100.0f;
    // Unsmoothed, so the target follows the finger from the press: smoothed
    // (the default) it starts from where the drag began.
    area.drag_smoothed = false;
    lay_out(page, w.c, dil::Rect{ 0, 0, 300, 100 });
    w.frame(page);

    w.press(page, 10, 10);
    w.move(page, 12, 10);
    check(!area.drag_active(), "drag.target: within the threshold it is no drag yet");
    w.move(page, 60, 40);
    check(area.drag_active(), "drag.target: past it, it is");
    check_near(knob.x, 50, "drag.target: the target follows the finger");
    check_near(knob.y, 0, "drag.target: along its axis only");
    w.move(page, 300, 40);
    check_near(knob.x, 100, "drag.target: within drag.maximumX");
    w.release(page, 300, 40);
    check(!area.drag_active(), "drag.target: let go, it is over");
}

int g_notches = 0;

void count_wheel(void*, float, float dy, float, float)
{
    g_notches += (int)dy;
}

DIL_TEST(Input, wheel_and_hover)
{
    World          w;
    dil::Rectangle box;
    fixed(box, 80, 80);
    dil::WheelHandler wheel;
    wheel.on_wheel = &count_wheel;
    wheel.attach(box);
    dil::HoverHandler hover;
    hover.attach(box);
    lay_out(box, w.c, dil::Rect{ 0, 0, 80, 80 });

    g_notches = 0;
    w.wheel(box, 40, 40, 2.0f);
    check(g_notches == 2, "the wheel reaches the handler under it");
    check_near(wheel.rotation(), 30, "two notches are thirty degrees");
    w.wheel(box, 200, 40, 2.0f);
    check(g_notches == 2, "and not one somewhere else");
    check(!hover.hovered(), "nothing hovers yet");
    w.hover(box, 40, 40);
    check(hover.hovered(), "a pointer over it hovers");
    check_near(hover.point_x(), 40, "and says where it is");
    w.hover(box, 200, 40);
    check(!hover.hovered(), "moved away, it does not");
    w.hover(box, 40, 40);
    check(hover.hovered(), "back again");
    w.leave(box);
    check(!hover.hovered(), "and a pointer that leaves the surface hovers nothing");

    // Away from the window's corner, as a popup's card is inside its shadow.
    lay_out(box, w.c, dil::Rect{ 24, 30, 80, 80 });
    w.hover(box, 40, 41);
    check_near(hover.point_x(), 16, "the point is from the item's own corner");
    check_near(hover.point_y(), 11, "down as well as across");
}

int   g_clicks = 0, g_double_clicks = 0, g_holds = 0, g_entered = 0, g_exited = 0, g_canceled = 0;
dil::MouseArea* g_refuser = nullptr;
float g_click_x = 0.0f, g_click_y = 0.0f;

void count_clicks(void*, float x, float y, int)     { ++g_clicks; g_click_x = x; g_click_y = y; }
void count_double_clicks(void*, float, float, int)  { ++g_double_clicks; }
void count_holds(void*, float, float, int)          { ++g_holds; }
void count_entered(void*)                           { ++g_entered; }
void count_exited(void*)                            { ++g_exited; }
void count_canceled(void*)                          { ++g_canceled; }

// What `onPressed: { accepted = false }` compiles to: the property, written
// while the press is being delivered.
void refuse_press(void*, float, float, int)
{
    if (g_refuser)
        g_refuser->accepted = false;
}

DIL_TEST(Input, mouse_area)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 200, 200);
    dil::MouseArea area;
    fixed(area, 100, 100);
    area.x = 50;
    area.y = 50;
    area.hover_enabled = true;
    area.press_and_hold_interval = 100.0f;   // ms
    area.on_clicked        = &count_clicks;
    area.on_double_clicked = &count_double_clicks;
    area.on_press_and_hold = &count_holds;
    area.on_entered        = &count_entered;
    area.on_exited         = &count_exited;
    area.on_canceled       = &count_canceled;
    page.add(&area);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 200 });
    check_rect(area, 50, 50, 100, 100, "a MouseArea is placed like an Item");

    g_clicks = g_double_clicks = g_holds = g_entered = g_exited = g_canceled = 0;
    w.tap(page, 100, 100);
    check(g_clicks == 1, "a press and release inside is a click");
    check_near(g_click_x, 50, "which says where it was, in the area's own pixels");
    check_near(g_click_y, 50, "on both axes");
    check(!area.pressed(), "and nothing is pressed afterwards");

    // MouseArea with a doubleClicked handler connected: the second
    // click IS the double -- doubleClicked instead of another clicked
    // (`if (!d->doubleClick) emit clicked()`). Without a handler, two quick
    // taps stay two clicks (mouse_area_plain_double below).
    w.tap(page, 101, 100);
    check(g_double_clicks == 1 && g_clicks == 1, "a second one soon after is the double click, not another click");

    g_clicks = g_holds = 0;
    w.press(page, 100, 100);
    check(area.pressed() && area.contains_press(), "pressed, and holding the press");
    w.idle(page, 10);
    check(g_holds == 1, "held past the interval");
    w.release(page, 100, 100);
    check(g_clicks == 0, "a press-and-hold is not also a click, as usual");

    // A finger is not a pointer that hovers: once it lifts it is over nothing,
    // even with hoverEnabled. A mouse coming over the area is.
    check(!area.contains_mouse(), "a lifted finger leaves nothing hovered");
    g_entered = g_exited = 0;
    w.hover(page, 100, 100);
    check(area.contains_mouse() && g_entered == 1, "the pointer entered");
    w.hover(page, 10, 10);
    check(!area.contains_mouse() && g_exited == 1, "and left");
    w.leave(page);

    g_canceled = 0;
    w.press(page, 100, 100);
    dil::input::cancel(w.c.time);
    w.frame(page);
    check(g_canceled == 1 && !area.pressed(), "a cancel ends the press");
}

// With no doubleClicked handler there is no double to speak of: two quick
// taps are two ordinary clicks, as MouseArea degrades them.
DIL_TEST(Input, mouse_area_plain_double)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 200, 200);
    dil::MouseArea area;
    fixed(area, 100, 100);
    area.x = 50;
    area.y = 50;
    area.on_clicked = &count_clicks;
    page.add(&area);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 200 });

    g_clicks = 0;
    w.tap(page, 100, 100);
    w.tap(page, 101, 100);
    check(g_clicks == 2, "two quick taps with nobody listening for the double are two clicks");
}

DIL_TEST(Input, mouse_area_accepted)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 200, 200);
    Tappable       under(1, 200, 200);
    dil::MouseArea area;
    fixed(area, 200, 200);
    page.add(&under.rect);
    page.add(&area);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 200 });

    g_log.clear();
    w.tap(page, 100, 100);
    check(g_log.empty(), "a MouseArea takes the press from what is underneath");

    area.on_pressed = &refuse_press;
    g_refuser       = &area;
    g_log.clear();
    w.tap(page, 100, 100);
    check(g_log == std::vector<int>({ 1 }), "accepted = false lets the press through");
    check(!area.pressed(), "and the area does not hold it");
    g_refuser = nullptr;
}

// A list 100 x 100 over a column that starts with a MouseArea and carries on
// with rows, so the area is in the viewport and the content is long enough to
// scroll.
DIL_TEST(Input, prevent_stealing)
{
    World w;
    dil::ScrollView     list;
    dil::VerticalLayout col;
    dil::MouseArea      area;
    dil::Rectangle      tail;
    fixed(list, 100, 100);
    fixed(area, 100, 60);
    fixed(tail, 100, 300);
    list.add(&col);
    col.add(&area);
    col.add(&tail);
    lay_out(list, w.c, dil::Rect{ 0, 0, 100, 100 });
    w.frame(list);
    check_rect(area, 0, 0, 100, 60, "the area is at the top of the list");

    area.prevent_stealing = true;
    w.drag(list, 50, 50, 50, 10, 8);
    check(area.pressed(), "preventStealing keeps the press");
    check_near(list.offset(), 0, "so the list does not scroll");
    w.release(list, 50, 10);

    area.prevent_stealing = false;
    w.drag(list, 50, 50, 50, 10, 8);
    check(!area.pressed(), "without it the list takes the drag");
    check(list.offset() > 0.0f, "and scrolls");
    w.idle(list, 10);
    w.release(list, 50, 10);
}

//-----------------------------------------------------------------------------
// Drag and drop
//-----------------------------------------------------------------------------

int g_dropped = 0, g_drag_entered = 0, g_drag_exited = 0, g_drag_moved = 0;
float g_drop_x = 0.0f, g_drop_y = 0.0f;

void count_dropped(void*, float x, float y) { ++g_dropped; g_drop_x = x; g_drop_y = y; }
void count_drag_entered(void*, float, float) { ++g_drag_entered; }
void count_drag_exited(void*)                { ++g_drag_exited; }
void count_drag_moved(void*, float, float)   { ++g_drag_moved; }

DIL_TEST(Input, drag_and_drop)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 300, 300);

    dil::Rectangle    chip;
    dil::DragAttached bag;
    fixed(chip, 60, 60);
    bag.keys  = { "fruit" };
    bag.hot_x = 30.0f;
    bag.hot_y = 30.0f;
    chip.drag = &bag;

    dil::DropArea basket;
    fixed(basket, 120, 120);
    basket.x    = 150.0f;
    basket.y    = 150.0f;
    basket.accept_keys = { "fruit" };
    basket.on_dropped          = &count_dropped;
    basket.on_entered          = &count_drag_entered;
    basket.on_exited           = &count_drag_exited;
    basket.on_position_changed = &count_drag_moved;

    dil::DropArea bin;
    fixed(bin, 120, 120);
    bin.x    = 150.0f;
    bin.y    = 10.0f;
    bin.accept_keys = { "veg" };
    bin.on_dropped = &count_dropped;

    page.add(&chip);
    page.add(&basket);
    page.add(&bin);
    lay_out(page, w.c, dil::Rect{ 0, 0, 300, 300 });

    g_dropped = g_drag_entered = g_drag_exited = g_drag_moved = 0;
    check(!dil::drag_active(), "nothing is being dragged");

    dil::drag_set_active(chip, bag, true);
    check(dil::drag_active(), "Drag.active starts it");
    w.frame(page);
    check(!basket.contains_drag(), "and it is not over the basket yet");

    // The chip moves, as a binding on a DragHandler's translation would move it.
    chip.x = 160.0f;
    chip.y = 160.0f;
    lay_out(page, w.c, dil::Rect{ 0, 0, 300, 300 });
    w.frame(page);
    check(basket.contains_drag() && g_drag_entered == 1, "over the basket, which says so");
    check(!bin.contains_drag(), "and not over the bin, whose keys it does not carry");

    chip.x = 170.0f;
    lay_out(page, w.c, dil::Rect{ 0, 0, 300, 300 });
    w.frame(page);
    check(g_drag_moved == 1, "moving inside it says where");

    // Asked for in a handler, landed at the end of the frame: by then the
    // dragged thing is where the screen shows it.
    dil::drag_drop(chip, bag);
    check(!dil::drag_active(), "asking for a drop ends the drag");
    check(g_dropped == 0, "and nothing has landed yet");
    w.frame(page);
    check(g_dropped == 1, "Drag.drop() drops it there");
    check_near(g_drop_x, 50, "which says where, in the area's own pixels");
    check_near(g_drop_y, 40, "on both axes");
    check(!basket.contains_drag(), "and nothing is over it any more");

    // Let go without dropping: the cancel, and nothing is dropped.
    g_dropped = 0;
    dil::drag_set_active(chip, bag, true);
    w.frame(page);
    check(basket.contains_drag(), "over it again");
    dil::drag_cancel(chip, bag);
    w.frame(page);
    check(g_dropped == 0 && !dil::drag_active(), "letting go without a drop drops nothing");
    check(g_drag_exited == 1, "and the basket hears it leave -- which a drop is not, as usual");

    // Keys that nothing takes.
    g_dropped = 0;
    bag.keys  = { "mineral" };
    dil::drag_set_active(chip, bag, true);
    w.frame(page);
    check(!basket.contains_drag(), "keys nobody takes are over nothing");
    dil::drag_drop(chip, bag);
    w.frame(page);
    check(g_dropped == 0, "and drop onto nothing");
}

// onEntered's `drag.accepted = false` (review 2026-11-20): the refusal holds
// while the drag moves on the area (the next move accepted it again), the
// area never says containsDrag nor hears the drop, and the area beneath it
// takes the drag, as the reference passes a refused DragEnter on.
int g_top_entered = 0, g_top_moved = 0, g_top_dropped = 0;
int g_low_entered = 0, g_low_dropped = 0;
void top_refuses(void* a, float, float)
{
    ++g_top_entered;
    static_cast<dil::DropArea*>(a)->drop_accepted = false;
}
void top_moved(void*, float, float) { ++g_top_moved; }
void top_dropped(void*, float, float) { ++g_top_dropped; }
void low_entered(void*, float, float) { ++g_low_entered; }
void low_dropped(void*, float, float) { ++g_low_dropped; }

DIL_TEST(Input, a_refused_drag_passes_to_the_area_beneath)
{
    World              w;
    dil::ItemContainer page;
    fixed(page, 300, 300);

    dil::Rectangle    chip;
    dil::DragAttached bag;
    fixed(chip, 20, 20);
    bag.keys  = { "fruit" };
    bag.hot_x = 10.0f;
    bag.hot_y = 10.0f;
    chip.drag = &bag;

    // The low area is made first: the later one is on top.
    dil::DropArea low;
    fixed(low, 200, 200);
    low.x           = 50.0f;
    low.y           = 50.0f;
    low.accept_keys = { "fruit" };
    low.on_entered  = &low_entered;
    low.on_dropped  = &low_dropped;

    dil::DropArea top;
    fixed(top, 100, 100);
    top.x                   = 100.0f;
    top.y                   = 100.0f;
    top.accept_keys         = { "fruit" };
    top.on_entered          = &top_refuses;
    top.entered_ctx         = &top;
    top.on_position_changed = &top_moved;
    top.on_dropped          = &top_dropped;

    page.add(&chip);
    page.add(&low);
    page.add(&top);
    chip.x = 130.0f;
    chip.y = 130.0f;
    lay_out(page, w.c, dil::Rect{ 0, 0, 300, 300 });

    g_top_entered = g_top_moved = g_top_dropped = g_low_entered = g_low_dropped = 0;
    dil::drag_set_active(chip, bag, true);
    w.frame(page);
    w.frame(page);
    check(g_top_entered == 1, "the top area hears the drag enter");
    check(!top.contains_drag(), "and, refusing it, does not say it holds it");
    check(low.contains_drag() && g_low_entered == 1, "the area beneath takes it");

    chip.x = 140.0f;
    lay_out(page, w.c, dil::Rect{ 0, 0, 300, 300 });
    w.frame(page);
    w.frame(page);
    check(!top.contains_drag() && g_top_moved == 0 && g_top_entered == 1,
          "moving on the refusing area does not accept it again");
    check(low.contains_drag(), "the area beneath still has it");

    dil::drag_drop(chip, bag);
    w.frame(page);
    check(g_top_dropped == 0, "the refusing area hears no drop");
    check(g_low_dropped == 1, "the area beneath takes the drop");

    // Nested and both accepting: only the top one has the drag (the one item).
    g_top_entered = g_low_entered = 0;
    top.on_entered = &low_entered;
    dil::drag_set_active(chip, bag, true);
    w.frame(page);
    w.frame(page);
    check(top.contains_drag() && !low.contains_drag(), "of two nested areas that accept, the top one has it");
    dil::drag_cancel(chip, bag);
    w.frame(page);
}

//-----------------------------------------------------------------------------
// Flickable
//-----------------------------------------------------------------------------

// A Flickable 100 x 100 over ten 50 px rows placed by y: content 500 tall.
struct Tall
{
    dil::Flickable flick;
    std::vector<std::unique_ptr<dil::Rectangle>> rows;

    Tall()
    {
        fixed(flick, 100, 100);
        for (int i = 0; i < 10; ++i)
        {
            rows.push_back(std::unique_ptr<dil::Rectangle>(new dil::Rectangle()));
            fixed(*rows.back(), 100, 50);
            rows.back()->y = 50.0f * (float)i;
            flick.add(rows.back().get());
        }
    }

    void settle(World& w)
    {
        lay_out(flick, w.c, dil::Rect{ 0, 0, 100, 100 });
        w.frame(flick);
    }
};

DIL_TEST(Input, flickable_content)
{
    World w;
    Tall  t;
    t.settle(w);

    check_near(t.flick.content_size().h, 500, "content is as tall as the children reach");
    check_near(t.flick.content_size().w, 100, "and as wide");
    check(t.flick.can_flick_v() && !t.flick.can_flick_h(), "so it runs vertically, not sideways");
    check_rect(*t.rows[3], 0, 150, 100, 50, "children are placed as an Item places them");

    t.flick.content_height = 800.0f;
    t.settle(w);
    check_near(t.flick.content_size().h, 800, "a contentHeight written replaces the extent");
    t.flick.content_height = -1.0f;
    t.settle(w);

    check(t.flick.at_y_beginning() && !t.flick.at_y_end(), "at the start, not the end");
    const float serial = t.flick.scroll_serial();
    t.flick.set_content_y(400.0f);
    w.frame(t.flick);
    check(t.flick.at_y_end(), "set to the end, it is at the end");
    check_rect(*t.rows[9], 0, 50, 100, 50, "and the last row is at the bottom of the viewport");
    check_near(t.flick.visible_height_ratio(), 0.2f, "a fifth of the content shows");
    check_near(t.flick.visible_y_position(), 0.8f, "from four fifths of the way down");
    check(t.flick.scroll_serial() != serial, "and the serial generated code polls has moved on");

    t.flick.set_content_y(900.0f);
    w.frame(t.flick);
    w.idle(t.flick, 40);
    check_near(t.flick.content_y(), 400, "a position past the end springs back to it");

    // A zoom writes a bigger contentHeight and a position past the old end in
    // the same frame: the new size holds already, and nothing springs back.
    t.flick.content_height = 1000.0f;
    t.flick.set_content_y(800.0f);
    w.frame(t.flick);
    check_near(t.flick.content_y(), 800, "a size and a position written together: no spring back");
    w.idle(t.flick, 10);
    check_near(t.flick.content_y(), 800, "and it stays there");
    t.flick.content_height = -1.0f;
    t.settle(w);
}

DIL_TEST(Input, flickable_drag_over)
{
    World w;
    Tall  t;
    t.settle(w);

    // Pulled down past the top, from the top: half of each 10 px. (A move that
    // started at the bound went the whole way, 2026-11-02 review: the stretch
    // is resisted both ways now, and a move is split where it crosses.)
    w.drag(t.flick, 50, 20, 50, 80, 6);
    check_near(t.flick.content_y(), -25, "pulled past the top, it follows at half speed");
    check_rect(*t.rows[0], 0, 25, 100, 50, "and the first row comes down with it");
    check(t.flick.dragging() && t.flick.moving(), "dragging, and moving");
    w.idle(t.flick, 10);
    check_near(t.flick.content_y(), -25, "held there, it stays");

    // Let go after resting: no throw, only the spring, a sixth of the way a frame.
    w.release(t.flick, 50, 80);
    check_near(t.flick.content_y(), -20.8333f, "let go, it springs back");
    w.idle(t.flick, 40);
    check_near(t.flick.content_y(), 0, "all the way to the top");
    check(!t.flick.moving(), "and rests");
}

// Two throws at the end, Android's ScrollView rule since 7ce6ab03
// (dil_flick.cpp handle_release): let go past an end while still pulling
// outwards, it is not thrown further out but springs back; thrown from inside
// towards the end, the throw carries it past, is braked, and springs back.
// (The first half used to expect the pulled-out release to carry on; the
// rule changed on purpose, 2026-10-20, and this test with it, 2026-10-21.)
DIL_TEST(Input, flickable_overshoot)
{
    World w;
    Tall  t;
    t.settle(w);

    // Near the end and pulled past it: 20 px a frame for three frames.
    t.flick.set_content_y(390.0f);
    w.frame(t.flick);
    w.drag(t.flick, 50, 80, 50, 20, 3);
    check_near(t.flick.content_y(), 415, "dragged past the end: 10 px inside, then half of the 30 past it");
    // Lifted still pulling outwards: no throw past the end, it heads back.
    w.release(t.flick, 50, 0);
    check(!t.flick.flicking() && !t.flick.dragging(), "let go pulling outwards past the end: no throw");
    w.idle(t.flick, 60);
    check_near(t.flick.content_y(), 400, "it springs back to the end");
    check(!t.flick.moving(), "and rests");

    // Thrown from inside towards the end: it carries on past it, braked.
    t.flick.set_content_y(300.0f);
    w.frame(t.flick);
    w.drag(t.flick, 50, 80, 50, 20, 3);
    check(t.flick.content_y() < 400.0f, "a finger that has not reached the end yet");
    w.release(t.flick, 50, 0);
    check(t.flick.flicking() && !t.flick.dragging(), "thrown: flicking, not dragging");
    float furthest = t.flick.content_y();
    int   frames   = 0;
    while (t.flick.vertical_velocity() > 0.0f && frames < 60)
    {
        w.idle(t.flick, 1);
        furthest = t.flick.content_y() > furthest ? t.flick.content_y() : furthest;
        ++frames;
    }
    check(furthest > 400.0f, "the throw carries it past the end");
    check(frames < 60, "braked past the end, it stops");
    w.idle(t.flick, 90);
    check_near(t.flick.content_y(), 400, "and springs back to it");
    check(!t.flick.moving(), "then rests");

    // StopAtBounds: neither a finger nor a throw takes it past.
    t.flick.bounds_behavior = dil::Flickable::Bounds::StopAtBounds;
    t.flick.set_content_y(390.0f);
    w.frame(t.flick);
    w.drag(t.flick, 50, 80, 50, 20, 3);
    check_near(t.flick.content_y(), 400, "StopAtBounds: a finger stops at the end");
    w.release(t.flick, 50, 20);
    check_near(t.flick.content_y(), 400, "and so does a throw");
    check(!t.flick.flicking(), "which ends there");

    t.flick.set_content_y(0.0f);
    w.frame(t.flick);
    w.drag(t.flick, 50, 20, 50, 80, 6);
    check_near(t.flick.content_y(), 0, "StopAtBounds: pulled at the top, it does not move");
    w.release(t.flick, 50, 80);

    // DragOverBounds: a finger may pull it past, a throw may not carry it.
    t.flick.bounds_behavior = dil::Flickable::Bounds::DragOverBounds;
    t.flick.set_content_y(390.0f);
    w.frame(t.flick);
    w.drag(t.flick, 50, 80, 50, 20, 3);
    check_near(t.flick.content_y(), 415, "DragOverBounds: a finger pulls it past the end");
    w.release(t.flick, 50, 20);
    check(t.flick.content_y() < 415.0f, "but let go it heads straight back");
    w.idle(t.flick, 40);
    check_near(t.flick.content_y(), 400, "to the end");

    // OvershootBounds: a throw may carry it past, a finger may not pull it.
    t.flick.bounds_behavior = dil::Flickable::Bounds::OvershootBounds;
    t.flick.set_content_y(390.0f);
    w.frame(t.flick);
    w.drag(t.flick, 50, 80, 50, 20, 3);
    check_near(t.flick.content_y(), 400, "OvershootBounds: a finger stops at the end");
    w.release(t.flick, 50, 20);
    check(t.flick.content_y() > 400.0f, "but a throw carries it past");
    w.idle(t.flick, 80);
    check_near(t.flick.content_y(), 400, "and it comes back");
}

DIL_TEST(Input, flickable_throw)
{
    World w;
    Tall  t;
    t.flick.content_height = 2000.0f;
    t.settle(w);

    // 30 px a frame for three frames, 1800 px per second, and lifted still
    // moving.
    w.drag(t.flick, 50, 90, 50, 0, 3);
    check_near(t.flick.content_y(), 60, "dragged 60 px past the threshold's 30");
    w.release(t.flick, 50, -30);
    // Android's fling (dil_fling.h): off at the finger's speed, as far and for
    // as long as its curve says -- not the constant deceleration.
    check(fabsf(t.flick.vertical_velocity() - 1800.0f) < 18.0f, "thrown at the finger's speed");
    int frames = 0;
    while (t.flick.moving() && frames < 120)
    {
        w.idle(t.flick, 1);
        ++frames;
    }
    check(fabsf(t.flick.content_y() - 60.0f - dil::fling::distance(1800.0f, 1.0f)) < 1.0f,
          "it coasts the curve's distance from where the drag left it");
    check(fabsf((float)frames / 60.0f - dil::fling::duration(1800.0f, 1.0f)) < 3.0f / 60.0f,
          "for the curve's time");
    check_near(t.flick.vertical_velocity(), 0, "then it stops");
    check(!t.flick.moving(), "and rests");

    t.flick.set_content_y(0.0f);
    t.flick.maximum_flick_velocity = 500.0f;
    w.frame(t.flick);
    w.drag(t.flick, 50, 90, 50, 0, 3);
    w.release(t.flick, 50, -30);
    check(t.flick.vertical_velocity() <= 500.0f && t.flick.vertical_velocity() > 450.0f,
          "no faster than maximumFlickVelocity");
    w.idle(t.flick, 60);

    t.flick.set_content_y(0.0f);
    t.flick.interactive = false;
    w.frame(t.flick);
    w.drag(t.flick, 50, 90, 50, 0, 3);
    w.release(t.flick, 50, 0);
    check_near(t.flick.content_y(), 0, "not interactive: a finger does nothing");
    w.wheel(t.flick, 50, 50, -1.0f);
    check_near(t.flick.content_y(), 0, "and neither does a wheel");
    t.flick.interactive = true;
    w.wheel(t.flick, 50, 50, -1.0f);
    check_near(t.flick.content_y(), 15, "interactive again, a notch moves it 15% of the viewport");
}

DIL_TEST(Input, flickable_in_scroll_view)
{
    // An outer ScrollView holding a Flickable 60 tall over 200 px of rows,
    // and a band below it.
    World               w;
    dil::ScrollView     outer;
    dil::VerticalLayout col;
    dil::Flickable      inner;
    dil::Rectangle      band;
    std::vector<std::unique_ptr<dil::Rectangle>> rows;
    fixed(outer, 100, 100);
    fixed(inner, 100, 60);
    fixed(band, 100, 300);
    outer.add(&col);
    col.add(&inner);
    col.add(&band);
    for (int i = 0; i < 5; ++i)
    {
        rows.push_back(std::unique_ptr<dil::Rectangle>(new dil::Rectangle()));
        fixed(*rows.back(), 100, 40);
        rows.back()->y = 40.0f * (float)i;
        inner.add(rows.back().get());
    }
    lay_out(outer, w.c, dil::Rect{ 0, 0, 100, 100 });
    w.frame(outer);

    // At the top, pulled down: Flickable pulls past its own top rather
    // than hand the drag on, because its bounds let a finger do that.
    w.drag(outer, 50, 10, 50, 50, 4);
    check(inner.content_y() < 0.0f, "a Flickable at its top pulls past it");
    check_near(outer.offset(), 0, "rather than hand the drag to the list around it");
    w.release(outer, 50, 50);
    w.idle(outer, 40);

    // With StopAtBounds it does hand it on, as a ScrollView does.
    inner.bounds_behavior = dil::Flickable::Bounds::StopAtBounds;
    outer.set_offset(50.0f);
    w.frame(outer);
    w.drag(outer, 50, 5, 50, 45, 4);
    check_near(inner.content_y(), 0, "StopAtBounds: the Flickable stays at its top");
    check(outer.offset() < 50.0f, "and the list around it takes the drag");
    w.release(outer, 50, 45);
    w.idle(outer, 40);
}

//-----------------------------------------------------------------------------
// ScrollBar and ScrollIndicator
//-----------------------------------------------------------------------------

DIL_TEST(Input, scroll_bar)
{
    World          w;
    Tall           t;
    dil::ScrollBar bar;
    bar.attach_to(t.flick, true);
    t.settle(w);

    check_rect(bar, 92, 2, 6, 96, "along the right edge, 6 px thick, inside 2 px of padding");
    check_near(bar.size(), 0.2f, "its size is the share of the content that shows");
    check(!bar.active(), "not active while nothing moves");

    w.drag(t.flick, 50, 80, 50, 40, 4);
    check(bar.active(), "active while the content is dragged");
    w.release(t.flick, 50, 40);
    w.idle(t.flick, 60);
    check(!bar.active(), "and not once it rests");

    // Hidden, as AsNeeded is once it has faded: a finger there reaches the content.
    const float before = t.flick.content_y();
    w.press(t.flick, 95, 50);
    check(!bar.pressed(), "a hidden bar cannot be taken hold of");
    w.release(t.flick, 95, 50);
    check_near(t.flick.content_y(), before, "and the content did not move");

    // AlwaysOn: the handle is 19.2 px of the 96 px track, with 76.8 px of room.
    bar.policy = dil::ScrollBar::Policy::AlwaysOn;
    t.flick.set_content_y(0.0f);
    w.frame(t.flick);
    w.press(t.flick, 95, 10);
    check(bar.pressed(), "a finger on the handle holds it");
    w.move(t.flick, 95, 48.4f);
    check_near(t.flick.content_y(), 200, "dragged half its room, the content moves half its way");
    w.release(t.flick, 95, 48.4f);
    check(!bar.pressed(), "and lets go");

    w.press(t.flick, 95, 90);
    check_near(t.flick.content_y(), 400, "a finger on the track brings the handle under it");
    w.release(t.flick, 95, 90);

    bar.policy = dil::ScrollBar::Policy::AlwaysOff;
    w.frame(t.flick);
    w.press(t.flick, 95, 10);
    check(!bar.pressed(), "AlwaysOff: there is nothing to hold");
    w.release(t.flick, 95, 10);
}

// Probe: a ScrollBar written as an element of its own. Its
// container places it; the Flickable drives it and leaves it alone; its
// background and contentItem lie over the track and the handle. Registered
// after scroll_bar (not scroll_bar_element's own file position) to match
// input-test.cpp's own main() call order.
DIL_TEST(Input, scroll_bar_element)
{
    World              w;
    dil::ItemContainer page;
    Tall               t;
    dil::ScrollBar     bar;
    dil::Rectangle     track;
    dil::Rectangle     handle;
    fixed(page, 200, 100);
    fixed(bar, 10, 100);
    page.add(&t.flick);
    page.add(&bar);
    bar.x = 150.0f;
    bar.background_item = &track;
    bar.content_item    = &handle;
    bar.policy          = dil::ScrollBar::Policy::AlwaysOn;
    bar.attach_standalone(t.flick, true);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 100 });
    w.frame(page);

    check(bar.standalone(), "written as an element, it is standalone");
    check_rect(bar, 150, 0, 10, 100, "where its container put it, not along the Flickable's edge");
    check_rect(track, 150, 0, 10, 100, "its background over the whole track");
    check_near(handle.frame.h, 20, "its contentItem over the handle: a fifth of the track");
    t.flick.set_content_y(400.0f);
    w.frame(page);
    lay_out(page, w.c, dil::Rect{ 0, 0, 200, 100 });
    w.frame(page);
    check_near(handle.frame.y, 80, "and it follows the content to the end");
    bar.active_override = true;
    check(bar.active(), "the writable active shows it");
}

DIL_TEST(Input, scroll_indicator)
{
    World                w;
    Tall                 t;
    dil::ScrollIndicator ind;
    ind.attach_to(t.flick, true);
    ind.policy = dil::ScrollBar::Policy::AlwaysOn;
    t.settle(w);

    check_rect(ind, 94, 2, 4, 96, "an indicator is thinner");
    w.press(t.flick, 96, 50);
    check(!ind.pressed(), "and cannot be taken hold of");
    w.move(t.flick, 96, 20);
    w.move(t.flick, 96, 10);
    check(t.flick.content_y() > 0.0f, "the finger drags the content instead");
    w.release(t.flick, 96, 10);
}

//-----------------------------------------------------------------------------
// Focus and keys
//-----------------------------------------------------------------------------

// What a Keys handler heard, and what it does with `accepted`: -1 leaves it as
// the handler found it.
struct KeyProbe
{
    const char* name;
    int         accept;
    int         key    = 0;
    int         mods   = 0;
    bool        repeat = false;
    std::string text;

    explicit KeyProbe(const char* n, int a = -1) : name(n), accept(a) {}
};

std::string g_heard;   // the probes that heard each key, in order

void probe_key(void* ctx, dil::KeyEvent& ev)
{
    KeyProbe& p = *static_cast<KeyProbe*>(ctx);
    p.key    = ev.key;
    p.mods   = ev.modifiers;
    p.repeat = ev.auto_repeat;
    p.text   = ev.text;
    if (!g_heard.empty())
        g_heard += ' ';
    g_heard += p.name;
    if (p.accept >= 0)
        ev.accepted = p.accept != 0;
}

void count_int(void* ctx)
{
    ++*static_cast<int*>(ctx);
}

// Whether routing accepted the key input::key() numbered `serial`, in the
// frame just routed.
bool accepted(uint32_t serial)
{
    for (const dil::input::KeyResult& r : dil::input::key_results())
        if (r.serial == serial)
            return r.accepted;
    return false;
}

DIL_TEST(Input, focus_scopes)
{
    World w;
    dil::ItemContainer root;
    dil::Rectangle     a, b, c, d;
    dil::FocusScope    scope;
    root.add(&a);
    root.add(&b);
    root.add(&scope);
    scope.add(&c);
    scope.add(&d);

    check(dil::focus::active(root) == nullptr, "focus: nobody has it at first");
    a.set_focus(true);
    check(a.has_focus() && a.active_focus(), "focus: asked for, a has it");
    b.set_focus(true);
    check(!a.has_focus() && !a.active_focus() && b.has_focus() && b.active_focus(),
          "focus: the last to ask in a scope has it");

    d.set_focus(true);
    check(d.has_focus() && !d.active_focus() && b.active_focus(),
          "focus: in a scope without focus, focus but not active focus");
    scope.set_focus(true);
    check(d.active_focus() && scope.active_focus() && !b.has_focus(),
          "focus: the scope takes it, and its own item has active focus");
    c.force_active_focus();
    check(c.active_focus() && !d.has_focus() && scope.has_focus(),
          "focus: forceActiveFocus inside the scope");
    b.force_active_focus();
    check(b.active_focus() && !scope.has_focus() && c.has_focus() && !c.active_focus(),
          "focus: leaving the scope keeps the focus inside it");

    w.idle(root, 1);
    b.visible = false;
    check(dil::focus::active(root) == nullptr && b.has_focus(),
          "focus: hidden, focus kept and active focus gone");
    b.visible = true;
    check(b.active_focus(), "focus: shown again, active focus back");

    scope.force_active_focus();
    check(c.active_focus(), "focus: back into the scope, to what had focus there");
    c.enabled = false;
    check(dil::focus::active(root) == &scope && scope.active_focus() && !c.active_focus(),
          "focus: disabled inside a scope, the scope keeps active focus");
    c.enabled = true;

    w.idle(root, 1);
    scope.set_focus(false);
    check(dil::focus::active(root) == nullptr && !b.has_focus(),
          "focus: taken, not queued -- b does not get it back");
}

DIL_TEST(Input, focus_destroyed)
{
    World w;
    dil::ItemContainer root;
    dil::Rectangle     keep;
    root.add(&keep);
    keep.set_focus(true);
    std::unique_ptr<dil::Rectangle> gone(new dil::Rectangle);
    root.add(gone.get());
    gone->set_focus(true);
    w.idle(root, 1);
    check(dil::focus::active(root) == gone.get(), "focus: the later item has it");

    root.children.pop_back();
    gone.reset();
    w.idle(root, 1);
    check(dil::focus::active(root) == nullptr && !keep.has_focus(),
          "focus: destroyed, it takes focus with it");
}

DIL_TEST(Input, keys)
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root, outer;
    dil::Rectangle     inner;
    root.add(&outer);
    outer.add(&inner);

    dil::KeysAttached ko, ki;
    KeyProbe po("outer"), pi("inner"), pl("inner.left"), pr("released");
    outer.keys      = &ko;
    inner.keys      = &ki;
    ko.on_pressed   = &probe_key;
    ko.pressed_ctx  = &po;
    ki.on_pressed   = &probe_key;
    ki.pressed_ctx  = &pi;
    ki.on_released  = &probe_key;
    ki.released_ctx = &pr;
    ki.add(Key_Left, &probe_key, &pl);

    g_heard.clear();
    uint32_t s = w.key_down(root, Key_Space);
    check(g_heard.empty() && !accepted(s) && !dil::input::wants_keys(),
          "keys: without focus a key reaches nobody");
    w.key_up(root, Key_Space);

    inner.set_focus(true);
    w.idle(root, 1);
    check(dil::input::wants_keys(), "keys: with an item focused, keys are wanted");

    g_heard.clear();
    s = w.key_down(root, Key_Space, 0, " ");
    check(g_heard == "inner outer" && !accepted(s),
          "keys: onPressed leaves a key unaccepted, and it goes on up");
    check(pi.text == " " && pi.key == Key_Space, "keys: key and text reach the handler");
    g_heard.clear();
    s = w.key_up(root, Key_Space);
    check(g_heard == "released" && !accepted(s), "keys: onReleased hears the release");

    g_heard.clear();
    s = w.key_down(root, Key_Left);
    check(g_heard == "inner.left" && accepted(s),
          "keys: a handler for the key accepts it, and nothing else hears it");

    pl.accept = 0;
    g_heard.clear();
    s = w.key_down(root, Key_Left);
    check(g_heard == "inner.left inner outer" && !accepted(s),
          "keys: a handler for the key that refuses it passes it to onPressed and up");

    pi.accept = 1;
    g_heard.clear();
    s = w.key_down(root, Key_Right, ShiftModifier, nullptr, true);
    check(g_heard == "inner" && accepted(s), "keys: onPressed that accepts stops the key");
    check(pi.mods == ShiftModifier && pi.repeat, "keys: modifiers and auto-repeat reach the handler");

    ki.enabled = false;
    g_heard.clear();
    s = w.key_down(root, Key_Right);
    check(g_heard == "outer" && !accepted(s), "keys: Keys.enabled false is passed over");
    ki.enabled = true;

    inner.enabled = false;
    g_heard.clear();
    s = w.key_down(root, Key_Right);
    check(g_heard.empty() && !accepted(s), "keys: a disabled item has no active focus, so nobody hears");
    inner.enabled = true;
}

DIL_TEST(Input, key_navigation)
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root;
    dil::Rectangle     a, b, c;
    root.add(&a);
    root.add(&b);
    root.add(&c);

    dil::KeyNavigationAttached na, nb, nc;
    na.right = &b;
    nb.left  = &a;
    nb.right = &c;
    nc.left  = &b;
    a.keynav = &na;
    b.keynav = &nb;
    c.keynav = &nc;

    a.set_focus(true);
    w.idle(root, 1);
    uint32_t s = w.key_down(root, Key_Right);
    check(b.active_focus() && accepted(s), "keynav: right moves focus and accepts");
    w.key(root, Key_Right);
    check(c.active_focus(), "keynav: right again");
    s = w.key_down(root, Key_Right);
    check(c.active_focus() && !accepted(s), "keynav: nowhere to go, the key goes on");
    w.key(root, Key_Left);
    w.key(root, Key_Left);
    check(a.active_focus(), "keynav: left back to the start");

    a.mirror = 1;
    a.resolve_mirror(false, false);
    s = w.key_down(root, Key_Right);
    check(a.active_focus() && !accepted(s), "keynav: mirrored, right reads KeyNavigation.left");
    w.key(root, Key_Left);
    check(b.active_focus(), "keynav: mirrored, left reads KeyNavigation.right");
    a.mirror = -1;
    a.resolve_mirror(false, false);

    a.force_active_focus();
    b.visible = false;
    w.key(root, Key_Right);
    check(c.active_focus(), "keynav: a hidden target is passed through, the same way");
    b.visible = true;

    s = w.key_up(root, Key_Left);
    check(accepted(s) && c.active_focus(), "keynav: the release of a key it navigates is accepted");

    dil::KeysAttached ka;
    KeyProbe          pa("a.right");
    ka.add(Key_Right, &probe_key, &pa);
    a.keys = &ka;
    a.force_active_focus();
    g_heard.clear();
    w.key(root, Key_Right);
    check(g_heard == "a.right" && a.active_focus(), "keynav: Keys written first hear the key first");
    // Whatever the order they are written in: Keys is before the item and
    // KeyNavigation after it.12 has them (review 2026-11-11d).
    na.before_keys = true;
    g_heard.clear();
    w.key(root, Key_Right);
    check(g_heard == "a.right" && a.active_focus(), "keynav: Keys hear the key first written before KeyNavigation too");
    // Keys.priority: Keys.AfterItem puts both after the item, newest first.
    ka.after_item = true;
    g_heard.clear();
    w.key(root, Key_Right);
    check(g_heard.empty() && b.active_focus(), "keynav: with Keys after the item, KeyNavigation written first hears it first");
    na.before_keys = false;
    a.force_active_focus();
    g_heard.clear();
    w.key(root, Key_Right);
    check(g_heard == "a.right" && a.active_focus(), "keynav: with Keys after the item, Keys written first hear it first");
}

DIL_TEST(Input, tab_chain)
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root;
    dil::Rectangle     a, b, hidden, d, c, x;
    dil::FocusScope    scope;
    root.add(&a);
    root.add(&b);
    root.add(&hidden);
    root.add(&scope);
    scope.add(&d);
    root.add(&c);
    root.add(&x);
    for (dil::Item* it : { (dil::Item*)&a, (dil::Item*)&b, (dil::Item*)&hidden, (dil::Item*)&d, (dil::Item*)&c })
        it->active_focus_on_tab = true;
    hidden.visible = false;

    uint32_t s = w.key_down(root, Key_Tab);
    check(a.active_focus() && accepted(s), "tab: with nothing focused, the first in the chain");
    w.key(root, Key_Tab);
    check(b.active_focus(), "tab: the next");
    w.key(root, Key_Tab);
    check(d.active_focus() && scope.has_focus(), "tab: past what is hidden, into a scope");
    w.key(root, Key_Tab);
    check(c.active_focus(), "tab: out of the scope");
    w.key(root, Key_Tab);
    check(a.active_focus(), "tab: round to the first");
    w.key(root, Key_Backtab, ShiftModifier);
    check(c.active_focus(), "tab: backtab goes back, round to the last");
    w.key(root, Key_Tab, ShiftModifier);
    check(d.active_focus(), "tab: shift+tab goes back too");
    s = w.key_down(root, Key_Tab, ControlModifier);
    check(d.active_focus() && !accepted(s), "tab: ctrl+tab is not the chain's");

    x.force_active_focus();
    w.key(root, Key_Tab);
    check(a.active_focus(), "tab: from outside the chain, the first");

    dil::KeysAttached kb;
    KeyProbe          pb("b.tab");
    kb.add(Key_Tab, &probe_key, &pb);
    b.keys = &kb;
    b.force_active_focus();
    g_heard.clear();
    w.key(root, Key_Tab);
    check(b.active_focus() && g_heard == "b.tab", "tab: a handler for Tab keeps it");
}

// A FocusScope that is a stop itself, holding the stop that has the focus:
// Shift+Tab passes the scope over, as the chain does (forcing focus on it
// hands it straight back to what it holds, so Shift+Tab never left it). Found
// by running random focus trees through and DIL, 2026-11-11.
DIL_TEST(Input, backtab_leaves_a_scope_that_is_a_stop)
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root;
    dil::Rectangle     before, inner, plain, after;
    dil::FocusScope    scope, outer, nested;
    root.add(&before);
    root.add(&scope);
    scope.add(&inner);
    root.add(&outer);
    outer.add(&nested);
    nested.add(&plain);
    root.add(&after);
    for (dil::Item* it : { (dil::Item*)&before, (dil::Item*)&scope, (dil::Item*)&inner, (dil::Item*)&outer,
                           (dil::Item*)&nested, (dil::Item*)&after })
        it->active_focus_on_tab = true;

    inner.force_active_focus();
    w.key(root, Key_Backtab);
    check(before.active_focus(), "backtab: out of a scope that is a stop, to the stop before it");   // inner: stuck

    // Forwards the scope is a stop like any other, and lands on what it holds.
    w.key(root, Key_Tab);
    check(inner.active_focus() && scope.has_focus(), "backtab: tab into the scope lands on what it holds");

    // What has the focus is no stop: its scopes are, each holding the focus.
    plain.force_active_focus();
    w.key(root, Key_Backtab);
    check(inner.active_focus(), "backtab: past every scope around the focus, to the stop before them");

    // A scope that does not hold the focus is still a stop going back.
    after.force_active_focus();
    w.key(root, Key_Backtab);
    check(plain.active_focus() && nested.has_focus(), "backtab: a scope without the focus is a stop");
}

DIL_TEST(Input, shortcuts)
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root, holder, other_root;
    dil::Rectangle     a;
    dil::Shortcut      save, inside, amb1, amb2, stray, back;
    root.add(&a);
    root.add(&holder);
    holder.add(&inside);
    root.add(&save);
    root.add(&amb1);
    root.add(&amb2);
    root.add(&back);
    other_root.add(&stray);

    int saves = 0, insides = 0, amb1_n = 0, amb2_n = 0, amb_act = 0, strays = 0, backs = 0;
    save.combos = { { 'S', ControlModifier } };
    save.on_activated = &count_int;
    save.activated_ctx = &saves;
    inside.combos = { { Key_F3, 0 } };
    inside.on_activated = &count_int;
    inside.activated_ctx = &insides;
    for (dil::Shortcut* sc : { &amb1, &amb2 })
    {
        sc->combos = { { Key_F2, 0 } };
        sc->on_activated = &count_int;
        sc->activated_ctx = &amb_act;
    }
    amb1.on_activated_ambiguously = &count_int;
    amb1.ambiguous_ctx = &amb1_n;
    amb2.on_activated_ambiguously = &count_int;
    amb2.ambiguous_ctx = &amb2_n;
    stray.combos = { { Key_F4, 0 } };
    stray.on_activated = &count_int;
    stray.activated_ctx = &strays;
    back.combos = { { Key_Tab, ShiftModifier } };
    back.on_activated = &count_int;
    back.activated_ctx = &backs;

    dil::KeysAttached ka;
    KeyProbe          pa("a", 1);
    ka.on_pressed  = &probe_key;
    ka.pressed_ctx = &pa;
    a.keys = &ka;
    a.set_focus(true);
    w.idle(root, 1);

    g_heard.clear();
    uint32_t s = w.key_down(root, 'S', ControlModifier);
    check(saves == 1 && g_heard.empty() && accepted(s), "shortcut: before the focused item");
    w.key(root, 's', ControlModifier);
    check(saves == 2, "shortcut: a letter in either case");
    g_heard.clear();
    w.key(root, 'S');
    check(saves == 2 && g_heard == "a", "shortcut: without its modifier, the key is an ordinary one");

    save.enabled = false;
    g_heard.clear();
    w.key(root, 'S', ControlModifier);
    check(saves == 2 && g_heard == "a", "shortcut: disabled, it does not hear it");
    save.enabled = true;

    // Disabled, what holds it does not matter. Hidden it does, which
    // the does not ask (review 2026-11-17): a Shortcut on a page not shown
    // changed what was on that page.
    holder.enabled = false;
    w.key(root, Key_F3);
    check(insides == 1, "shortcut: what holds it disabled does not matter");
    holder.visible = false;
    w.key(root, Key_F3);
    check(insides == 1, "shortcut: what holds it hidden keeps it from firing");

    save.auto_repeat = false;
    g_heard.clear();
    s = w.key_down(root, 'S', ControlModifier, nullptr, true);
    check(saves == 2 && g_heard.empty() && accepted(s), "shortcut: a repeat it does not want is still taken");
    save.auto_repeat = true;

    w.key(root, Key_F2);
    w.key(root, Key_F2);
    w.key(root, Key_F2);
    check(amb1_n == 2 && amb2_n == 1 && amb_act == 0, "shortcut: ambiguous presses go to each in turn");

    g_heard.clear();
    w.key(root, Key_F4);
    check(strays == 0 && g_heard == "a", "shortcut: one in another tree does not hear it");

    w.key(root, Key_Backtab, ShiftModifier);
    check(backs == 1, "shortcut: backtab is shift+tab");

    a.set_focus(false);
    w.idle(root, 1);
    check(dil::input::wants_keys(), "shortcut: with nothing focused, keys are still wanted");
}

// A bound sequence: text read while running, as dilc reads a literal one.
DIL_TEST(Input, shortcut_bound_sequence)
{
    using namespace dil::keys;
    World w;
    dil::ItemContainer root;
    dil::Rectangle     a;
    dil::Shortcut      sc;
    root.add(&a);
    root.add(&sc);
    int n = 0;
    sc.on_activated  = &count_int;
    sc.activated_ctx = &n;

    sc.set_sequence_text("Ctrl+Shift+N");
    w.idle(root, 1);
    w.key(root, 'N', ControlModifier | ShiftModifier);
    check(n == 1, "bound sequence: its text is a combination");

    // Both bound: the Shortcut hears both, as the does (review 2026-11-20:
    // setting one cleared the other).
    sc.set_sequence_list({ "F5", "ctrl+r" });
    w.key(root, 'N', ControlModifier | ShiftModifier);
    check(n == 2 && sc.sequence_text() == "Ctrl+Shift+N", "bound sequences: the bound sequence is still heard");
    w.key(root, Key_F5);
    w.key(root, 'R', ControlModifier);
    check(n == 4 && sc.sequence_list().size() == 2, "bound sequences: each of the list, any case");

    sc.set_sequence_text("Ctrl+K, Ctrl+C");
    w.key(root, 'K', ControlModifier);
    w.key(root, 'C', ControlModifier);
    check(n == 5, "bound sequence: presses that follow one another");
    w.key(root, Key_F5);
    check(n == 6, "and the list is still heard beside it");

    sc.set_sequence_text("Ctrl++");
    w.key(root, '+', ControlModifier);
    check(n == 7, "bound sequence: Ctrl++ is the plus key");

    sc.set_sequence_list({});
    sc.set_sequence_text("not a key");
    w.key(root, Key_F5);
    check(n == 7 && sc.combos.empty(), "bound sequence: text that is no combination hears nothing");

    sc.set_sequence_text("");
    check(sc.combos.empty(), "bound sequence: empty, none");
}

DIL_TEST(Input, focus_stack_pages)
{
    using namespace dil::keys;
    World w;
    dil::StackLayout   pages;
    dil::ItemContainer first, second;
    dil::Rectangle     a, b;
    pages.add(&first);
    pages.add(&second);
    first.add(&a);
    second.add(&b);
    a.active_focus_on_tab = true;
    b.active_focus_on_tab = true;

    b.set_focus(true);
    pages.current_index = 0;
    check(dil::focus::active(pages) == nullptr && b.has_focus(),
          "focus: on a page a StackLayout is not showing, no active focus");
    w.key(pages, Key_Tab);
    check(a.active_focus(), "tab: the chain is the page shown");
    w.key(pages, Key_Tab);
    check(a.active_focus(), "tab: ...and only it");

    pages.current_index = 1;
    check(!a.active_focus() && dil::focus::active(pages) == nullptr,
          "focus: its page hidden, a loses active focus");
    b.force_active_focus();
    check(b.active_focus(), "focus: on the page shown, active focus");
}

} // namespace

// A label's mnemonic (dil_mnemonic.h, review 2026-11-20): `&&` pairs are
// passed over, so "Save && &Quit" marks Q, and is drawn "Save & Quit".
DIL_TEST(Input, mnemonic_text)
{
    namespace mn = dil::mnemonic;
    check(mn::key("&Delete") == 'D' && mn::shown("&Delete") == "Delete", "&Delete: D, drawn Delete");
    check(mn::key("Save && &Quit") == 'Q', "a && before the mark: the mark is still found");
    check(mn::shown("Save && &Quit") == "Save & Quit", "and the && is drawn as one &");
    check(mn::before("Save && &Quit") == "Save & ", "what comes before the mark, as drawn");
    check(mn::key("Fish && Chips") == 0 && mn::shown("Fish && Chips") == "Fish & Chips", "only && marks nothing");
    check(mn::shown("A&B&C") == "AB&C" && mn::key("A&B&C") == 'B', "only the first mark is taken");
    check(mn::key("Trailing&") == 0 && mn::shown("Trailing&") == "Trailing&", "a last & marks nothing");
}
