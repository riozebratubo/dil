// pathview-runtime-test.cpp ported onto dil/test. Same
// dil::PathView against a hand-written delegate -- no .dil, no dilc -- same
// checks, just DIL_TESTs instead of a hand-rolled check()/main().
//
//   .\tests\runtime-models-views\pathview-runtime-dtest.ps1
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_pathview.h"
#include "dil/test/dil_test.h"

#include <cmath>
#include <math.h>

#include <memory>
#include <string>
#include <vector>

namespace {

void check(bool ok, const std::string& what)
{
    EXPECT2(ok, what);
}

void same(long got, long want, const std::string& what)
{
    check(got == want, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

void near(float got, float want, const std::string& what, float tol = 0.01f)
{
    check(fabsf(got - want) <= tol, what + " (got " + std::to_string(got) + ", want " + std::to_string(want) + ")");
}

struct Copy
{
    dil::Rectangle item;
    int            row    = 0;
    int            placed = 0;
};

struct Scope
{
    int rows = 8;
    std::vector<std::unique_ptr<Copy>> copies;
    int made = 0, dropped = 0, placed = 0;

    static int count(void* s) { return static_cast<Scope*>(s)->rows; }

    static void* make(void* s, int row, const dil::Ctx*)
    {
        Scope& sc = *static_cast<Scope*>(s);
        auto   cp = std::make_unique<Copy>();
        cp->row   = row;
        cp->item.w_mode = dil::SizeMode::Affine;
        cp->item.w_off  = 20.0f;
        cp->item.h_mode = dil::SizeMode::Affine;
        cp->item.h_off  = 20.0f;
        Copy* raw = cp.get();
        sc.copies.push_back(std::move(cp));
        ++sc.made;
        return raw;
    }

    static void drop(void* s, void* copy)
    {
        Scope& sc = *static_cast<Scope*>(s);
        for (size_t i = 0; i < sc.copies.size(); ++i)
            if (sc.copies[i].get() == copy)
            {
                sc.copies.erase(sc.copies.begin() + (long)i);
                ++sc.dropped;
                return;
            }
    }

    static dil::Item* item(void* copy) { return &static_cast<Copy*>(copy)->item; }
    static void index(void* copy, int row) { static_cast<Copy*>(copy)->row = row; }

    Scope* self = this;
    static Scope* g;
    static void placed_hook(void* copy, const dil::Ctx*)
    {
        ++static_cast<Copy*>(copy)->placed;
        ++g->placed;
    }

    dil::ViewDelegate hooks()
    {
        g = this;
        dil::ViewDelegate d;
        d.scope  = this;
        d.count  = &count;
        d.make   = &make;
        d.drop   = &drop;
        d.item   = &item;
        d.index  = &index;
        d.placed = &placed_hook;
        return d;
    }
};
Scope* Scope::g = nullptr;

const float kDt   = 0.016f;
double      g_now = 0.0;

void frame(dil::PathView& v)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 200.0f }, 1.0f);
    dil::route_input(f.ctx, v);
    v.measure(f.ctx, dil::Constraints{ 0.0f, 400.0f, 0.0f, 200.0f });
    v.resolve_mirror(false, false);
    v.arrange(f.ctx, dil::Rect{ 0.0f, 0.0f, 400.0f, 200.0f });
    v.tick(f.ctx);
    dil::end(f);
}

void frames(dil::PathView& v, int n)
{
    for (int i = 0; i < n; ++i)
        frame(v);
}

// Where row r's copy's centre is, or -1000 when it has none.
float cx(const dil::PathView& v, int r)
{
    const dil::Item* it = v.item_at_index(r);
    return it ? it->frame.x + it->frame.w * 0.5f : -1000.0f;
}

// A straight line along y = 100, with an attribute: 1 at the start, 2 half way.
struct Line
{
    dil::ViewPath  path;
    dil::PathStep  a, b;
    dil::PathMark  at_start, half;

    void onto(dil::PathView& v)
    {
        v.path = &path;
        path.start_x = 0.0f;
        path.start_y = 100.0f;
        a.kind = dil::PathStep::Kind::Line;
        a.x = 200.0f;
        a.y = 100.0f;
        b.kind = dil::PathStep::Kind::Line;
        b.x = 400.0f;
        b.y = 100.0f;
        at_start.attribute = 0;
        at_start.value     = 1.0f;
        half.attribute     = 0;
        half.value         = 2.0f;
        path.attribute_count = 1;
        path.add_mark(&at_start);
        path.add_step(&a);
        path.add_mark(&half);
        path.add_step(&b);
    }
};

} // namespace

DIL_TEST(PathViewRuntime, placement)
{
    Scope s;
    dil::PathView v;
    Line line;
    line.onto(v);
    v.delegate = s.hooks();
    frame(v);

    same(v.rows, 8, "eight rows");
    same(v.live_count(), 8, "every row on the path has a copy");
    near(v.path_length(), 400.0f, "the path is 400 long");
    check(!v.path_closed(), "an open path");
    near(cx(v, 0), 0.0f, "row 0 at the start: the range's beginning");
    near(cx(v, 2), 100.0f, "row 2 a quarter of the way");
    near(cx(v, 7), 350.0f, "row 7 seven eighths");
    same((long)v.item_at_index(2)->frame.y, 90, "centred on the path");
    same(v.current_index(), 0, "row 0 is current");

    // 1 at the start, 2 half way, and back to 1 at the end, as the are.
    near(v.attribute(0, 0), 1.0f, "attribute at the start");
    near(v.attribute(2, 0), 1.5f, "a quarter of the way: between 1 and 2");
    near(v.attribute(4, 0), 2.0f, "half way");
    near(v.attribute(6, 0), 1.5f, "on its way back");
    check(v.on_path(5), "on the path");
    near(v.attribute_at(0, 0.125f), 1.25f, "attribute_at");

    // Going to row 2: eased over 300 ms, the shorter way.
    const int told = s.placed;
    v.set_current_index(2);
    frame(v);
    check(v.moving(), "moving to the row");
    same(v.current_index(), 2, "current at once");
    frames(v, 30);
    check(!v.moving(), "and still");
    near(v.offset(), 6.0f, "offset 6: row 2 at the start");
    near(cx(v, 2), 0.0f, "row 2 at the start");
    near(cx(v, 1), 350.0f, "row 1 went round to the end");
    check(s.placed > told, "copies were told they moved");
    near(v.attribute(4, 0), 1.5f, "attributes follow the rows");

    // Round the end: 7 to 0 goes on, not back.
    v.set_current_index(7);
    frames(v, 30);
    near(v.offset(), 1.0f, "row 7 at the start");
    v.increment_current_index();
    frame(v);
    frame(v);
    const float mid = v.offset();
    check(mid < 1.0f && mid > 0.0f, "incrementing moves the offset down: " + std::to_string(mid));
    frames(v, 30);
    same(v.current_index(), 0, "wrapped to row 0");
    near(v.offset(), 0.0f, "offset 0");
    v.decrement_current_index();
    frame(v);
    frame(v);
    check(v.offset() > 0.0f && v.offset() < 1.0f, "decrementing moves it up: " + std::to_string(v.offset()));
    frames(v, 30);
    same(v.current_index(), 7, "back to 7");

    // positionViewAtIndex: at once.
    v.position_view_at_index(4, dil::PathView::Beginning);
    frame(v);
    near(cx(v, 4), 0.0f, "positioned at the beginning");
    same(v.current_index(), 4, "and current, the range being enforced");
    same(v.index_at(100.0f, 100.0f), 6, "indexAt finds the copy under a point");
    same(v.index_at(100.0f, 10.0f), -1, "and none off it");
}

DIL_TEST(PathViewRuntime, items_and_cache)
{
    Scope s;
    s.rows = 20;
    dil::PathView v;
    Line line;
    line.onto(v);
    v.path_item_count = 4;
    v.delegate = s.hooks();
    frame(v);
    same(v.live_count(), 4, "pathItemCount: four copies");
    near(cx(v, 1), 100.0f, "spaced by a quarter");
    check(v.item_at_index(4) == nullptr, "row 4 is off the path");

    v.cache_item_count = 2;
    v.set_offset(0.5f);
    frame(v);
    same(v.live_count(), 6, "two more in the cache");
    int on = 0;
    for (int r = 0; r < 20; ++r)
        on += v.on_path(r) ? 1 : 0;
    same(on, 4, "still four on the path");
    near(cx(v, 0), 50.0f, "offset 0.5: row 0 half a row in");
    check(v.copy_at(19) != nullptr && !v.on_path(19), "row 19 waits in the cache, off the path");

    // Flicked along: the copies stay bounded, whatever passes.
    int most = 0;
    for (int i = 0; i < 100; ++i)
    {
        v.set_offset((float)i * 0.37f);
        frame(v);
        most = v.live_count() > most ? v.live_count() : most;
    }
    check(most <= 6, "never more than the path and the cache: " + std::to_string(most));
    check(s.made - s.dropped == v.live_count(), "every copy dropped is gone");
}

DIL_TEST(PathViewRuntime, percents)
{
    Scope s;
    dil::PathView v;
    dil::ViewPath path;
    dil::PathStep a, b;
    dil::PathMark pct;
    v.path = &path;
    path.start_x = 0.0f;
    path.start_y = 50.0f;
    a.kind = dil::PathStep::Kind::Line;
    a.x = 100.0f;
    a.y = 50.0f;
    b.kind = dil::PathStep::Kind::Line;
    b.x = 400.0f;
    b.y = 50.0f;
    pct.attribute = -1;
    pct.value     = 0.5f;
    path.add_step(&a);
    path.add_mark(&pct);
    path.add_step(&b);
    v.delegate = s.hooks();
    frame(v);
    // Half the rows in the first 100 px, half in the other 300.
    near(cx(v, 2), 50.0f, "row 2 of 8 half way along the first stretch");
    near(cx(v, 4), 100.0f, "row 4 where the percent is");
    near(cx(v, 6), 250.0f, "row 6 half way along the second");
}

DIL_TEST(PathViewRuntime, closed_and_model)
{
    Scope s;
    s.rows = 6;
    dil::PathView v;
    // A closed square, 100 a side.
    dil::ViewPath path;
    dil::PathStep l1, l2, l3, l4;
    v.path = &path;
    path.start_x = 50.0f;
    path.start_y = 50.0f;
    for (dil::PathStep* st : { &l1, &l2, &l3, &l4 })
        st->kind = dil::PathStep::Kind::Line;
    l1.x = 150.0f; l1.y = 50.0f;
    l2.x = 150.0f; l2.y = 150.0f;
    l3.x = 50.0f;  l3.y = 150.0f;
    l4.x = 50.0f;  l4.y = 50.0f;
    path.add_step(&l1);
    path.add_step(&l2);
    path.add_step(&l3);
    path.add_step(&l4);
    v.delegate = s.hooks();
    frame(v);
    check(v.path_closed(), "a closed path");
    near(v.path_length(), 400.0f, "400 round");

    v.set_current_index(3);
    frames(v, 30);
    same(v.current_index(), 3, "row 3 current");
    const float off = v.offset();

    // Rows inserted before the current one: it stays current, and where it is.
    s.rows = 8;
    dil::ModelOp ins;
    ins.kind  = dil::ModelOp::Insert;
    ins.first = 0;
    ins.last  = 1;
    v.model_ops(&ins, 1, 8);
    frame(v);
    same(v.current_index(), 5, "the current row moved down by two");
    near(v.offset(), off, "the offset stays");
    near(cx(v, 5), 50.0f, "and it is still at the start");

    // Rows removed after it: the offset takes them out.
    s.rows = 6;
    dil::ModelOp rem;
    rem.kind  = dil::ModelOp::Remove;
    rem.first = 6;
    rem.last  = 7;
    v.model_ops(&rem, 1, 6);
    frame(v);
    same(v.current_index(), 5, "current unchanged");
    near(cx(v, 5), 50.0f, "still at the start");
    same(v.live_count(), 6, "six copies");

    // The current row removed: the one before it.
    s.rows = 5;
    rem.first = 5;
    rem.last  = 5;
    v.model_ops(&rem, 1, 5);
    frame(v);
    same(v.current_index(), 4, "the last row is current");
    same(v.live_count(), 5, "five copies");

    // Every row gone, and back.
    s.rows = 0;
    v.set_count(0);
    frame(v);
    same(v.live_count(), 0, "none");
    s.rows = 3;
    v.set_count(3);
    frame(v);
    same(v.live_count(), 3, "three again");
}

namespace {

// Drags along the line y = 100 from x0 to x1 over `steps` frames, then lets go.
void drag(dil::PathView& v, float x0, float x1, int steps)
{
    dil::input::press(1, x0, 100.0f, g_now);
    frame(v);
    for (int i = 1; i <= steps; ++i)
    {
        dil::input::move(1, x0 + (x1 - x0) * (float)i / (float)steps, 100.0f, g_now);
        frame(v);
    }
    dil::input::release(1, x1, 100.0f, g_now);
    frame(v);
}

} // namespace

DIL_TEST(PathViewRuntime, dragging)
{
    Scope s;
    dil::PathView v;
    Line line;
    line.onto(v);
    v.delegate = s.hooks();
    frame(v);

    // Slowly, two rows back along the path: 100 px of 50 a row.
    drag(v, 100.0f, 0.0f, 60);
    frames(v, 40);
    near(v.offset(), 6.0f, "dragged two rows on", 0.05f);
    same(v.current_index(), 2, "row 2 is at the start now");
    check(!v.moving(), "and at rest");

    // Part of a row: it settles on the nearest one.
    drag(v, 100.0f, 120.0f, 60);
    frames(v, 60);
    const float o = v.offset();
    near(o, std::round(o), "came to rest on a row", 0.01f);

    // A flick: further, still on a row.
    v.set_current_index(0);
    frames(v, 30);
    drag(v, 300.0f, 150.0f, 3);
    check(v.flicking() || v.moving(), "thrown");
    frames(v, 200);
    const float f = v.offset();
    near(f, std::round(f), "a flick comes to rest on a row", 0.01f);
    check(!v.moving(), "and stops");

    // Not interactive: nothing moves.
    v.interactive = false;
    const float before = v.offset();
    drag(v, 100.0f, 0.0f, 20);
    frames(v, 30);
    near(v.offset(), before, "a view that is not interactive stays");
}

// 2026-11-02 review (dil-framework-review-1102c).
namespace {

// A frame `dt` seconds after the last: a host asked for none in between (a
// finger held still), so the one that ends the gap has all of it for its dt.
void frame_after(dil::PathView& v, float dt)
{
    g_now += dt;
    dil::set_frame_time(dt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 200.0f }, 1.0f);
    dil::route_input(f.ctx, v);
    v.measure(f.ctx, dil::Constraints{ 0.0f, 400.0f, 0.0f, 200.0f });
    v.resolve_mirror(false, false);
    v.arrange(f.ctx, dil::Rect{ 0.0f, 0.0f, 400.0f, 200.0f });
    v.tick(f.ctx);
    dil::end(f);
}

} // namespace

// The snap after a release eases over highlightMoveDuration, even when the
// release ends a still hold: the frame it arrives in had the whole hold for
// its dt, and summed, that ended the glide in its first frame.
DIL_TEST(PathViewRuntime, a_snap_after_a_hold_still_eases)
{
    Scope s;
    dil::PathView v;
    Line line;
    line.onto(v);
    v.delegate = s.hooks();
    frame(v);
    dil::input::press(1, 100.0f, 100.0f, g_now);
    frame(v);
    for (int i = 1; i <= 20; ++i)
    {
        dil::input::move(1, 100.0f - (float)i, 100.0f, g_now);
        frame(v);
    }
    const float held = v.offset();
    check(fabsf(held - std::round(held)) > 0.1f, "held between rows");
    dil::input::release(1, 80.0f, 100.0f, g_now + 2.0);
    frame_after(v, 2.0f);
    check(v.moving(), "the snap is under way after its first frame");
    frames(v, 30);   // 480 ms: past its 300
    const float o = v.offset();
    near(o - std::round(o), 0.0f, "and on a row once done", 0.01f);
    check(!v.moving(), "and at rest");
}

// As the modelUpdated(): a view at rest that enforces its range keeps the
// current row at the range's start through inserts and removals.
DIL_TEST(PathViewRuntime, rows_added_or_removed_keep_the_current_row_in_place)
{
    Scope s;
    dil::PathView v;
    Line line;
    line.onto(v);
    v.delegate = s.hooks();
    frames(v, 3);
    const float at0 = cx(v, 0);

    s.rows = 10;
    v.set_count(10);   // appended past the current row, at offset 0
    frames(v, 3);
    same(v.current_index(), 0, "append: row 0 is still current");
    near(v.offset(), 0.0f, "append: the offset stays");
    near(cx(v, 0), at0, "append: and row 0 stays where it was", 0.5f);

    v.set_current_index(3);
    frames(v, 40);
    const float at3 = cx(v, 3);
    s.rows = 12;
    v.set_count(12);
    frames(v, 3);
    same(v.current_index(), 3, "append: row 3 is still current");
    near(cx(v, 3), at3, "append: and still where it was", 0.5f);

    s.rows = 6;
    v.set_count(6);   // removed past the current row
    frames(v, 3);
    same(v.current_index(), 3, "remove: row 3 is still current");
    near(v.offset(), 3.0f, "remove: the offset is the current row's");
    near(cx(v, 3), at3, "remove: and row 3 still where it was", 0.5f);
}

// Without an enforced range the highlight makes its own way to the current
// row, a step a frame: the frame that ends an idle spell moves it no further
// than one at 30 Hz would.
DIL_TEST(PathViewRuntime, the_highlight_eases_after_an_idle_spell)
{
    Scope s;
    dil::PathView v;
    Line line;
    line.onto(v);
    v.delegate = s.hooks();
    dil::Rectangle hl;
    hl.w_mode = dil::SizeMode::Affine;
    hl.w_off  = 10.0f;
    hl.h_mode = dil::SizeMode::Affine;
    hl.h_off  = 10.0f;
    v.highlight            = &hl;
    v.highlight_range_mode = dil::PathView::NoHighlightRange;
    frames(v, 5);
    const float x0 = hl.frame.x;
    v.set_current_index(4);
    frame_after(v, 2.0f);
    const float x1 = hl.frame.x;
    frames(v, 60);
    const float x2 = hl.frame.x;
    check(fabsf(x2 - x0) > 50.0f, "the highlight moves to row 4");
    check(fabsf(x1 - x0) < 0.5f * fabsf(x2 - x0), "less than half of the way in the frame after the spell");
}
