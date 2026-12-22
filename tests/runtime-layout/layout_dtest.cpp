// Checks v5's positioning runtime without a screen, ported onto dil/test:
// frames are compared with numbers worked out by hand
// from the rules, exactly as layout-test.cpp did, but each stage is now a
// registered DIL_TEST instead of one line in a hand-rolled tally.
//
//   tests\runtime-layout\layout-dtest.ps1
//
// Everything is in px with no scale, so a number here is the number in the
// frame. Text is left out: it needs a font, and what is under test is where
// things go, not how wide a string is.
#include "dil/test/dil_test.h"

#include "dil/runtime/dil.h"

#include <math.h>
#include <stdio.h>

#include <vector>

namespace {

bool near(float a, float b) { return fabsf(a - b) < 0.01f; }

void check_rect(const dil::Item& it, float x, float y, float w, float h, const char* what)
{
    const dil::Rect& f = it.frame;
    char msg[192];
    snprintf(msg, sizeof(msg), "%s: got %.2f,%.2f %.2fx%.2f, want %.2f,%.2f %.2fx%.2f", what,
             (double)f.x, (double)f.y, (double)f.w, (double)f.h, (double)x, (double)y, (double)w, (double)h);
    EXPECT2(near(f.x, x) && near(f.y, y) && near(f.w, w) && near(f.h, h), msg);
}

void check_size(dil::Size s, float w, float h, const char* what)
{
    char msg[128];
    snprintf(msg, sizeof(msg), "%s: got %.2fx%.2f, want %.2fx%.2f", what, (double)s.w, (double)s.h,
              (double)w, (double)h);
    EXPECT2(near(s.w, w) && near(s.h, h), msg);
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

dil::Constraints unbounded() { return dil::Constraints{}; }

dil::Constraints box(float w, float h)
{
    dil::Constraints c;
    c.max_w = w;
    c.max_h = h;
    return c;
}

// Lays `root` out into a rect, as a component's layout() does.
void lay_out(dil::Item& root, const dil::Ctx& c, dil::Rect r)
{
    // A tree built by hand here writes fields straight, with no generated code
    // to mark what it changed (dil::relayout()): lay all of it out, as a
    // screen's layout did before it measured only what changed.
    dil::relayout_all();
    root.measure(c, box(r.w, r.h));
    root.resolve_mirror(false, false);   // as the generated layout() does
    root.arrange(c, r);
}

dil::AnchorRef line(dil::Item& it, dil::AnchorLine l) { return dil::AnchorRef{ &it, l }; }

// A press and a release at one point, routed through `root` as a generated
// build() routes them (v6).
void tap_at(dil::Item& root, const dil::Ctx& base, float x, float y)
{
    dil::Ctx f = base;
    dil::input::press(1, x, y, 0.0);
    dil::input::begin_frame(f);
    dil::route_input(f, root);
    dil::input::end_frame();
    dil::input::release(1, x, y, 0.05);
    dil::input::begin_frame(f);
    dil::route_input(f, root);
    dil::input::end_frame();
}

//-----------------------------------------------------------------------------
// Stage 1: Item, x, y, z, implicit size
//-----------------------------------------------------------------------------

std::vector<int> g_log;

// Records the order it is painted in, and takes a tap when it has an id.
struct Mark : dil::Rectangle
{
    int id = 0;
    void paint(const dil::Ctx&) override { g_log.push_back(id); }
};

void on_tap(void* ctx) { g_log.push_back(*static_cast<int*>(ctx)); }

DIL_TEST(Layout, stage1)
{
    const dil::Ctx c;

    // The extent of the children, from the item's own corner.
    {
        dil::ItemContainer item;
        dil::Rectangle     a, b;
        fixed(a, 40, 40);
        fixed(b, 40, 20);
        b.x = 30;
        item.add(&a);
        item.add(&b);
        item.w_mode = dil::SizeMode::Content;
        check_size(item.measure(c, unbounded()), 70, 40, "extent of two children");
        check_size(item.implicit_size(c), 70, 40, "implicit size is the extent");

        lay_out(item, c, dil::Rect{ 100, 200, 300, 100 });
        check_rect(a, 100, 200, 40, 40, "first child at its corner");
        check_rect(b, 130, 200, 40, 20, "second child at x 30");

        b.y = -10;
        check_size(item.measure(c, unbounded()), 70, 40, "a child above the corner adds nothing");
    }

    // A child's fill and percentages are of the item's own size.
    {
        dil::ItemContainer item;
        dil::Rectangle     fill, half;
        fill.h_mode = dil::SizeMode::Affine;
        fill.h_off  = 10;
        half.w_mode = dil::SizeMode::Affine;
        half.w_frac = 0.5f;
        half.h_mode = dil::SizeMode::Affine;
        half.h_frac = 0.25f;
        half.x      = 20;
        item.add(&fill);
        item.add(&half);
        lay_out(item, c, dil::Rect{ 0, 0, 300, 80 });
        check_rect(fill, 0, 0, 300, 10, "fill takes the item's width");
        check_rect(half, 20, 0, 150, 20, "50% and 25% of the item");
    }

    // A child written larger than the item is that large: an Item puts each
    // child at its own size. Found in v7 stage 6, where a band
    // meant to overflow a clipped card stopped at the card's edge.
    {
        dil::ItemContainer item;
        dil::Rectangle     wide, fill;
        fixed(wide, 160, 16);
        wide.x = -30;
        fill.h_mode = dil::SizeMode::Affine;
        fill.h_off  = 10;
        item.add(&wide);
        item.add(&fill);
        lay_out(item, c, dil::Rect{ 0, 0, 100, 60 });
        check_rect(wide, -30, 0, 160, 16, "an explicit width wider than the item is kept");
        check_rect(fill, 0, 0, 100, 10, "while fill is still the item's width");
    }

    // implicitWidth given a value, and an empty item.
    {
        dil::ItemContainer item;
        dil::Rectangle     a;
        fixed(a, 40, 40);
        item.add(&a);
        item.w_mode     = dil::SizeMode::Content;
        item.implicit_w = 120;
        check_size(item.measure(c, unbounded()), 120, 40, "implicitWidth replaces the extent");
        check_size(item.implicit_size(c), 120, 40, "and is what implicitWidth reads");

        dil::ItemContainer empty;
        empty.w_mode = dil::SizeMode::Content;
        check_size(empty.measure(c, box(300, 300)), 0, 0, "nothing inside is 0 x 0");
    }

    // A Rectangle holding nothing measures as it always did.
    {
        dil::Rectangle r;
        check_size(r.measure(c, box(300, 300)), 300, 0, "a childless Rectangle fills, 0 tall");
    }

    // z: lowest first, ties in the order added; taps the other way round.
    {
        dil::ItemContainer item;
        Mark a, b, d, e;
        a.id = 1; a.z = 2;
        b.id = 2; b.z = 1;
        d.id = 3;
        e.id = 4; e.z = 1;
        for (Mark* m : { &a, &b, &d, &e })
        {
            fixed(*m, 50, 50);
            item.add(m);
        }
        lay_out(item, c, dil::Rect{ 0, 0, 100, 100 });

        g_log.clear();
        item.render(c);
        EXPECT2(g_log == std::vector<int>({ 3, 2, 4, 1 }), "paint order by z, ties as written");

        // As onClicked compiles since v6: a TapHandler that takes the press.
        dil::TapHandler ta, tb, td, te;
        dil::TapHandler* const handlers[] = { &ta, &tb, &td, &te };
        int k = 0;
        for (Mark* m : { &a, &b, &d, &e })
        {
            dil::TapHandler& t = *handlers[k++];
            t.on_tapped    = &on_tap;
            t.tap_ctx      = &m->id;
            t.accept_press = true;
            t.attach(*m);
        }
        g_log.clear();
        tap_at(item, c, 10, 10);
        EXPECT2(g_log == std::vector<int>({ 1 }), "the highest z takes the tap");

        a.z = -1;
        g_log.clear();
        tap_at(item, c, 10, 10);
        EXPECT2(g_log == std::vector<int>({ 4 }), "a tie goes to the later one");

        g_log.clear();
        item.render(c);
        EXPECT2(g_log == std::vector<int>({ 1, 3, 2, 4 }), "a negative z paints first");
    }

    // A child reaching outside an unclipped item still takes a tap there.
    {
        dil::ItemContainer item;
        Mark out;
        out.id = 7;
        fixed(out, 20, 20);
        out.x = 90;
        dil::TapHandler to;
        to.on_tapped    = &on_tap;
        to.tap_ctx      = &out.id;
        to.accept_press = true;
        to.attach(out);
        item.add(&out);
        fixed(item, 100, 100);
        lay_out(item, c, dil::Rect{ 0, 0, 100, 100 });

        g_log.clear();
        tap_at(item, c, 105, 5);
        EXPECT2(g_log == std::vector<int>({ 7 }), "a tap outside the item, on its child");

        item.clip = true;
        g_log.clear();
        tap_at(item, c, 105, 5);
        EXPECT2(g_log.empty(), "clipped, the part outside takes nothing");
    }
}

//-----------------------------------------------------------------------------
// Stage 2: anchors
//-----------------------------------------------------------------------------

DIL_TEST(Layout, stage2)
{
    using dil::AnchorLine;
    const dil::Ctx c;

    // Left and right, with margins and one per-edge margin: the width is theirs.
    {
        dil::ItemContainer parent;
        dil::Rectangle     bar;
        dil::Anchors       a;
        fixed(bar, 40, 10);                       // the 40 is overridden
        a.left         = line(parent, AnchorLine::Left);
        a.right        = line(parent, AnchorLine::Right);
        a.margins      = 8;
        a.right_margin = 20;
        bar.anchors = &a;
        parent.add(&bar);
        lay_out(parent, c, dil::Rect{ 10, 20, 300, 100 });
        check_rect(bar, 18, 20, 272, 10, "left and right decide the width, margins in");
    }

    // One anchor keeps the item's own size; a centre centres it.
    {
        dil::ItemContainer parent;
        dil::Rectangle     r1, r2, r3;
        dil::Anchors       a1, a2, a3;
        fixed(r1, 40, 10);
        fixed(r2, 50, 20);
        fixed(r3, 20, 20);
        a1.right   = line(parent, AnchorLine::Right);
        a1.margins = 4;
        a2.hcenter = line(parent, AnchorLine::HCenter);
        a2.vcenter = line(parent, AnchorLine::VCenter);
        a2.hcenter_offset = 10;
        a3.bottom        = line(parent, AnchorLine::Bottom);
        a3.bottom_margin = 5;
        r3.x = 7;
        r1.anchors = &a1;
        r2.anchors = &a2;
        r3.anchors = &a3;
        parent.add(&r1);
        parent.add(&r2);
        parent.add(&r3);
        lay_out(parent, c, dil::Rect{ 0, 0, 300, 100 });
        check_rect(r1, 256, 0, 40, 10, "right with a margin, y from its own y");
        check_rect(r2, 135, 40, 50, 20, "both centres, with a horizontal offset");
        check_rect(r3, 7, 75, 20, 20, "bottom with its own margin, x from its own x");
    }

    // Following a sibling written after it: that sibling is placed first.
    {
        dil::ItemContainer parent;
        dil::Rectangle     follower, leader;
        dil::Anchors       a;
        fixed(follower, 30, 30);
        fixed(leader, 40, 20);
        leader.x = 50;
        leader.y = 10;
        a.left        = line(leader, AnchorLine::Right);
        a.left_margin = 6;
        a.top         = line(leader, AnchorLine::Top);
        follower.anchors = &a;
        parent.add(&follower);
        parent.add(&leader);
        lay_out(parent, c, dil::Rect{ 0, 0, 300, 100 });
        check_rect(follower, 96, 10, 30, 30, "to the right of a later sibling");
    }

    // A chain of anchored siblings, written in the opposite order.
    {
        dil::ItemContainer parent;
        dil::Rectangle     a, b, d;
        dil::Anchors       aa, ab, ad;
        fixed(a, 20, 10);
        fixed(b, 20, 10);
        fixed(d, 20, 10);
        aa.left = line(b, AnchorLine::Right);
        ab.left = line(d, AnchorLine::Right);
        ad.left = line(parent, AnchorLine::Left);
        ad.left_margin = 10;
        a.anchors = &aa;
        b.anchors = &ab;
        d.anchors = &ad;
        parent.add(&a);
        parent.add(&b);
        parent.add(&d);
        lay_out(parent, c, dil::Rect{ 0, 0, 300, 100 });
        check_rect(d, 10, 0, 20, 10, "the head of the chain");
        check_rect(b, 30, 0, 20, 10, "the middle");
        check_rect(a, 50, 0, 20, 10, "the tail, written first");

        // A second pass places everything again, once.
        ad.left_margin = 0;
        lay_out(parent, c, dil::Rect{ 0, 0, 300, 100 });
        check_rect(a, 40, 0, 20, 10, "a second arrange follows the change");
    }

    // An edge and a centre decide the size between them.
    {
        dil::ItemContainer parent;
        dil::Rectangle     r;
        dil::Anchors       a;
        a.left    = line(parent, AnchorLine::Left);
        a.left_margin = 10;
        a.hcenter = line(parent, AnchorLine::HCenter);
        a.top     = line(parent, AnchorLine::Top);
        a.vcenter = line(parent, AnchorLine::VCenter);
        r.anchors = &a;
        parent.add(&r);
        lay_out(parent, c, dil::Rect{ 0, 0, 300, 100 });
        check_rect(r, 10, 0, 280, 100, "left + horizontalCenter, top + verticalCenter");
    }

    // A baseline: anything but text has its baseline at its top.
    {
        dil::ItemContainer parent;
        dil::Rectangle     target, r;
        dil::Anchors       a;
        fixed(target, 50, 30);
        target.y = 20;
        fixed(r, 10, 10);
        a.baseline        = line(target, AnchorLine::Baseline);
        a.baseline_offset = 3;
        a.left            = line(target, AnchorLine::Right);
        r.anchors = &a;
        parent.add(&target);
        parent.add(&r);
        lay_out(parent, c, dil::Rect{ 0, 0, 300, 100 });
        check_rect(r, 50, 23, 10, 10, "baseline of a box is its top, plus the offset");
    }

    // Anchored on an axis, a child adds nothing to the extent on that axis.
    {
        dil::ItemContainer item;
        dil::Rectangle     plain, pinned;
        dil::Anchors       a;
        fixed(plain, 40, 40);
        fixed(pinned, 100, 10);
        pinned.y = 60;
        a.right = line(item, AnchorLine::Right);
        pinned.anchors = &a;
        item.add(&plain);
        item.add(&pinned);
        item.w_mode = dil::SizeMode::Content;
        check_size(item.measure(c, unbounded()), 40, 70, "extent leaves out the anchored axis");
    }

    // Two anchors: the child is measured against the width they give, so what
    // fills inside it fills that.
    {
        dil::ItemContainer parent, holder;
        dil::Rectangle     inner;
        dil::Anchors       a;
        a.left    = line(parent, AnchorLine::Left);
        a.right   = line(parent, AnchorLine::Right);
        a.margins = 10;
        holder.anchors = &a;
        holder.h_mode  = dil::SizeMode::Affine;
        holder.h_off   = 30;
        inner.h_mode   = dil::SizeMode::Affine;
        inner.h_off    = 5;
        holder.add(&inner);
        parent.add(&holder);
        lay_out(parent, c, dil::Rect{ 0, 0, 300, 100 });
        check_rect(holder, 10, 0, 280, 30, "a holder between two anchors");
        check_rect(inner, 10, 0, 280, 5, "and its filling child is as wide");
    }
}

//-----------------------------------------------------------------------------
// Stage 3: Row, Column, Flow and Grid, with sizes and positions worked out by
// hand.
//-----------------------------------------------------------------------------

DIL_TEST(Layout, stage3)
{
    const dil::Ctx c;

    // Row: one after another at their own sizes, after padding, with spacing.
    {
        dil::Row       row;
        dil::Rectangle a, b;
        row.spacing      = 5;
        row.padding      = 10;
        row.left_padding = 20;
        fixed(a, 30, 20);
        fixed(b, 40, 50);
        row.add(&a);
        row.add(&b);
        check_size(row.measure(c, unbounded()), 105, 70, "a Row is as big as what it holds");
        lay_out(row, c, dil::Rect{ 0, 0, 105, 70 });
        check_rect(a, 20, 10, 30, 20, "first child after the left padding, at the top");
        check_rect(b, 55, 10, 40, 50, "second after the spacing");
    }

    // Across the line: by alignment, and never stretched.
    {
        dil::Row       row;
        dil::Rectangle a, b, d;
        fixed(a, 10, 40);
        fixed(b, 10, 10);
        fixed(d, 10, 10);
        b.align = dil::Align::Center;
        d.align = dil::Align::End;
        row.add(&a);
        row.add(&b);
        row.add(&d);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 40 });
        check_rect(a, 0, 0, 10, 40, "stretch is the start, at its own height");
        check_rect(b, 10, 15, 10, 10, "centred across the row");
        check_rect(d, 20, 30, 10, 10, "at the end of the row");
    }

    // Right to left: from the right edge back.
    {
        dil::Row       row;
        dil::Rectangle a, b;
        row.spacing       = 4;
        row.right_to_left = true;
        fixed(a, 10, 10);
        fixed(b, 20, 10);
        row.add(&a);
        row.add(&b);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 90, 0, 10, 10, "the first child at the right edge");
        check_rect(b, 66, 0, 20, 10, "the second to its left");
    }

    // Column, with an alignment across it.
    {
        dil::Column    col;
        dil::Rectangle a, b;
        col.spacing = 3;
        fixed(a, 40, 10);
        fixed(b, 20, 20);
        b.align = dil::Align::End;
        col.add(&a);
        col.add(&b);
        check_size(col.measure(c, unbounded()), 40, 33, "a Column's size");
        lay_out(col, c, dil::Rect{ 0, 0, 40, 33 });
        check_rect(a, 0, 0, 40, 10, "top child");
        check_rect(b, 20, 13, 20, 20, "second at the right, after the spacing");
    }

    // A percentage across a Row is of the Row's height; along it, of nothing.
    {
        dil::Row       row;
        dil::Rectangle a;
        a.w_mode = dil::SizeMode::Affine;
        a.w_off  = 12;
        a.h_mode = dil::SizeMode::Affine;
        a.h_frac = 0.5f;
        row.h_mode = dil::SizeMode::Affine;
        row.h_off  = 50;
        row.add(&a);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(a, 0, 0, 12, 25, "50% of the Row's height");
    }

    // Flow: lines that wrap at its width.
    {
        dil::Flow      flow;
        dil::Rectangle k[5];
        flow.spacing = 10;
        for (int i = 0; i < 5; ++i)
        {
            fixed(k[i], 40, i == 1 ? 30.0f : 20.0f);
            flow.add(&k[i]);
        }
        check_size(flow.measure(c, box(100, dil::kUnbounded)), 100, 90, "two lines of two and one");
        lay_out(flow, c, dil::Rect{ 0, 0, 100, 90 });
        check_rect(k[0], 0, 0, 40, 20, "first line, first");
        check_rect(k[1], 50, 0, 40, 30, "first line, second");
        check_rect(k[2], 0, 40, 40, 20, "second line starts below the tallest");
        check_rect(k[3], 50, 40, 40, 20, "second line, second");
        check_rect(k[4], 0, 70, 40, 20, "third line");

        flow.right_to_left = true;
        lay_out(flow, c, dil::Rect{ 0, 0, 100, 90 });
        check_rect(k[0], 60, 0, 40, 20, "right to left, from the right edge");
        check_rect(k[1], 10, 0, 40, 30, "and leftwards");
    }

    // Flow top to bottom wraps at its height.
    {
        dil::Flow      flow;
        dil::Rectangle k[3];
        flow.top_to_bottom = true;
        flow.spacing       = 5;
        flow.w_mode        = dil::SizeMode::Content;
        flow.h_mode        = dil::SizeMode::Affine;
        flow.h_off         = 90;
        for (int i = 0; i < 3; ++i)
        {
            fixed(k[i], 20, 40);
            flow.add(&k[i]);
        }
        check_size(flow.measure(c, unbounded()), 45, 90, "two columns");
        lay_out(flow, c, dil::Rect{ 0, 0, 45, 90 });
        check_rect(k[1], 0, 45, 20, 40, "down the first column");
        check_rect(k[2], 25, 0, 20, 40, "the next column");
    }

    // Grid: four columns unless told, each track as big as its largest.
    {
        dil::Grid      grid;
        dil::Rectangle k[5];
        const float sizes[5][2] = { { 10, 10 }, { 20, 5 }, { 10, 30 }, { 15, 15 }, { 12, 12 } };
        grid.spacing = 2;
        for (int i = 0; i < 5; ++i)
        {
            fixed(k[i], sizes[i][0], sizes[i][1]);
            grid.add(&k[i]);
        }
        check_size(grid.measure(c, unbounded()), 63, 44, "four columns, two rows");
        lay_out(grid, c, dil::Rect{ 0, 0, 63, 44 });
        check_rect(k[1], 14, 0, 20, 5, "second column after the widest of the first");
        check_rect(k[3], 48, 0, 15, 15, "fourth column");
        check_rect(k[4], 0, 32, 12, 12, "wrapped under the tallest of the first row");
    }

    // Columns given, and the item alignments inside a cell.
    {
        dil::Grid      grid;
        dil::Rectangle a, b, d;
        grid.columns      = 2;
        grid.h_item_align = dil::Align::Center;
        grid.v_item_align = dil::Align::End;
        fixed(a, 10, 10);
        fixed(b, 30, 20);
        fixed(d, 20, 5);
        grid.add(&a);
        grid.add(&b);
        grid.add(&d);
        lay_out(grid, c, dil::Rect{ 0, 0, 50, 25 });
        check_rect(a, 5, 10, 10, 10, "centred in a 20 wide cell, at the bottom of a 20 tall row");
        check_rect(b, 20, 0, 30, 20, "fills its own cell");
        check_rect(d, 0, 20, 20, 5, "second row");

        grid.right_to_left = true;
        lay_out(grid, c, dil::Rect{ 0, 0, 50, 25 });
        check_rect(a, 35, 10, 10, 10, "right to left, the first column is at the right");
        check_rect(b, 0, 0, 30, 20, "and the second at the left");
    }

    // Top to bottom, with rows given.
    {
        dil::Grid      grid;
        dil::Rectangle a, b, d;
        grid.rows          = 2;
        grid.top_to_bottom = true;
        grid.spacing       = 1;
        fixed(a, 10, 10);
        fixed(b, 10, 10);
        fixed(d, 10, 10);
        grid.add(&a);
        grid.add(&b);
        grid.add(&d);
        lay_out(grid, c, dil::Rect{ 0, 0, 21, 21 });
        check_rect(b, 0, 11, 10, 10, "down the first column");
        check_rect(d, 11, 0, 10, 10, "then the second");
    }
}

//-----------------------------------------------------------------------------
// Stage 4: Layout.* in the box layouts and GridLayout, DIL's own sharing left
// as it was, and StackLayout.
//-----------------------------------------------------------------------------

DIL_TEST(Layout, stage4)
{
    const dil::Ctx c;

    // No Layout.*: room shared by stretch exactly as before, and a stretching
    // child held at its maximum leaves the rest unused, as DIL always did.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a, b;
        fixed(a, 20, 10);
        fixed(b, 20, 10);
        a.stretch = 1;
        b.stretch = 1;
        a.max_w   = 50;
        row.add(&a);
        row.add(&b);
        lay_out(row, c, dil::Rect{ 0, 0, 200, 10 });
        check_rect(a, 0, 0, 50, 10, "stretch capped by maxWidth, as before");
        check_rect(b, 50, 0, 100, 10, "the other keeps its share, as before");
    }

    // Layout.fillWidth, preferredWidth, maximumWidth and margins, as the reference shares
    // them: 400 wide, 8 apart; a fixed 60, a filler preferring 40, a filler
    // capped at 80, and a fixed 50 with margins of 4. The capped one stops at
    // 80 and the rest of its share goes to the other filler.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        fix, grows, capped, marg;
        dil::LayoutAttached   lf, lg, lc, lm;
        row.spacing = 8;
        row.h_mode  = dil::SizeMode::Affine;
        row.h_off   = 32;
        lf.pref_w = 60;
        lg.fill_w = 1;
        lg.pref_w = 40;
        lc.fill_w = 1;
        capped.max_w = 80;
        lm.pref_w  = 50;
        lm.margins = 4;
        fix.layout    = &lf;
        grows.layout  = &lg;
        capped.layout = &lc;
        marg.layout   = &lm;
        for (dil::Item* it : { (dil::Item*)&fix, (dil::Item*)&grows, (dil::Item*)&capped, (dil::Item*)&marg })
            row.add(it);
        lay_out(row, c, dil::Rect{ 0, 0, 400, 32 });
        check_rect(fix, 0, 0, 60, 32, "fixed at its preferred width");
        check_rect(grows, 68, 0, 178, 32, "the filler takes what the capped one could not");
        check_rect(capped, 254, 0, 80, 32, "a filler stops at its maximum");
        check_rect(marg, 346, 4, 50, 24, "inside its margins, on both axes");
    }

    // fillWidth false keeps the preferred width whatever stretch says.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a, b;
        dil::LayoutAttached   la, lb;
        la.pref_w = 30;
        la.fill_w = 0;
        a.stretch = 1;
        lb.fill_w = 1;
        a.layout  = &la;
        b.layout  = &lb;
        row.add(&a);
        row.add(&b);
        lay_out(row, c, dil::Rect{ 0, 0, 200, 10 });
        check_rect(a, 0, 0, 30, 10, "fill false beats stretch");
        check_rect(b, 30, 0, 170, 10, "the filler takes the rest");
    }

    // Too little room: fillers give some back, in proportion to how far each is
    // above its minimum; a child with no Layout.* keeps its size.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a, b, d;
        dil::LayoutAttached   la, lb;
        la.pref_w = 80;
        la.fill_w = 1;
        a.min_w   = 40;
        lb.pref_w = 60;
        lb.fill_w = 1;
        fixed(d, 20, 10);
        a.layout = &la;
        b.layout = &lb;
        row.add(&a);
        row.add(&b);
        row.add(&d);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 0, 0, 56, 10, "shrunk 60% of the way to its minimum of 40");
        check_rect(b, 56, 0, 24, 10, "shrunk 60% of the way to 0");
        check_rect(d, 80, 0, 20, 10, "no Layout.*, no shrinking");
    }

    // Across: fillHeight false keeps the preferred height, placed by alignment.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a;
        dil::LayoutAttached   la;
        fixed(a, 10, 30);
        la.fill_h = 0;
        la.pref_h = 10;
        a.align   = dil::Align::Center;
        a.layout  = &la;
        row.add(&a);
        lay_out(row, c, dil::Rect{ 0, 0, 100, 40 });
        check_rect(a, 0, 15, 10, 10, "preferred height, centred across the row");
    }

    // Margins along a column count as room taken.
    {
        dil::VerticalLayout col;
        dil::Rectangle      a, b;
        dil::LayoutAttached la;
        col.spacing = 2;
        fixed(a, 10, 10);
        fixed(b, 10, 10);
        la.top_margin    = 3;
        la.bottom_margin = 5;
        a.layout = &la;
        col.add(&a);
        col.add(&b);
        col.w_mode = dil::SizeMode::Content;
        check_size(col.measure(c, unbounded()), 10, 30, "a column's height counts the margins");
        lay_out(col, c, dil::Rect{ 0, 0, 10, 30 });
        check_rect(a, 0, 3, 10, 10, "after its top margin");
        check_rect(b, 0, 20, 10, 10, "after the bottom margin and the spacing");
    }

    // GridLayout: a child given its cell, and the flow going on from it, as
    // GridLayout places them (the reference run: a 0 0, b in row 1 column 1, d at
    // row 2 column 0 -- it once took the free cell beside a, review
    // 2026-11-04); fill false and a vertical alignment inside the cell.
    {
        dil::GridLayout     grid;
        dil::Rectangle      a, b, d;
        dil::LayoutAttached lb;
        grid.columns = 2;
        fixed(a, 30, 20);
        fixed(b, 20, 10);
        fixed(d, 25, 15);
        lb.row     = 1;
        lb.column  = 1;
        lb.fill_w  = 0;
        lb.fill_h  = 0;
        lb.v_align = dil::Align::End;
        b.layout = &lb;
        grid.add(&a);
        grid.add(&b);
        grid.add(&d);
        lay_out(grid, c, dil::Rect{ 0, 0, 50, 45 });
        check_rect(a, 0, 0, 30, 20, "first child flows into the first cell");
        check_rect(b, 30, 20, 20, 10, "the second is in the cell it asked for, at its own width");
        check_rect(d, 0, 30, 30, 15, "the third flows on from the second's cell, to the next row");
    }

    // A vertical alignment flag, with fillHeight not written: the child keeps
    // its own height and is centred in a taller row, as a reference label is.
    {
        dil::GridLayout     grid;
        dil::Rectangle      label, field;
        dil::LayoutAttached ll;
        grid.columns = 2;
        fixed(label, 30, 10);
        fixed(field, 50, 30);
        ll.v_align   = dil::Align::Center;
        label.layout = &ll;
        grid.add(&label);
        grid.add(&field);
        lay_out(grid, c, dil::Rect{ 0, 0, 80, 30 });
        check_rect(label, 0, 10, 30, 10, "centred on a row the field makes taller");
        check_rect(field, 30, 0, 50, 30, "the field fills its cell");
    }

    // StackLayout: as big as its largest child, only the current page laid
    // out -- another when it is shown -- and only the current
    // one painted and tapped.
    {
        dil::StackLayout st;
        Mark             p0, p1;
        p0.id = 1;
        p1.id = 2;
        fixed(p0, 30, 10);
        fixed(p1, 20, 40);
        st.add(&p0);
        st.add(&p1);
        st.w_mode        = dil::SizeMode::Content;
        st.clip          = false;   // no draw list here to clip with
        st.current_index = 1;
        check_size(st.measure(c, unbounded()), 30, 40, "as big as the largest child");
        lay_out(st, c, dil::Rect{ 0, 0, 30, 40 });
        check_rect(p1, 0, 0, 30, 40, "the current page gets the whole rect");
        check_rect(p0, 0, 0, 0, 0, "a hidden page is not laid out");
        st.current_index = 0;
        lay_out(st, c, dil::Rect{ 0, 0, 30, 40 });
        check_rect(p0, 0, 0, 30, 40, "shown, it is");
        st.current_index = 1;

        g_log.clear();
        st.render(c);
        EXPECT2(g_log == std::vector<int>({ 2 }), "only the current page paints");

        dil::TapHandler t0, t1;
        t0.on_tapped = &on_tap;
        t0.tap_ctx   = &p0.id;
        t0.attach(p0);
        t1.on_tapped = &on_tap;
        t1.tap_ctx   = &p1.id;
        t1.attach(p1);
        g_log.clear();
        tap_at(st, c, 5, 5);
        EXPECT2(g_log == std::vector<int>({ 2 }), "only the current page takes a tap");

        st.current_index = 5;
        g_log.clear();
        st.render(c);
        EXPECT2(g_log.empty(), "an index past the pages shows nothing");
    }
}

//-----------------------------------------------------------------------------
// Stage 5: mirroring and right-to-left layout. lay_out() hands the root
// nothing to inherit, as the generated layout() does.
//-----------------------------------------------------------------------------

DIL_TEST(Layout, stage5)
{
    using dil::AnchorLine;
    const dil::Ctx c;

    // An anchor on a mirrored item swaps sides, margin and all; one whose
    // parent mirrors without handing it down stays as written; x is never
    // mirrored.
    {
        dil::ItemContainer parent;
        dil::Rectangle     pinned, placed;
        dil::Anchors       a;
        fixed(pinned, 20, 10);
        fixed(placed, 10, 10);
        placed.x      = 5;
        a.left        = line(parent, AnchorLine::Left);
        a.left_margin = 10;
        pinned.anchors = &a;
        parent.add(&pinned);
        parent.add(&placed);

        parent.mirror = 1;
        lay_out(parent, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(pinned, 10, 0, 20, 10, "mirrored without childrenInherit: the child is not");

        parent.mirror_children = true;
        lay_out(parent, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(pinned, 70, 0, 20, 10, "inherited: left 10 becomes right 10");
        check_rect(placed, 5, 0, 10, 10, "x stays where it was written");
    }

    // A centre offset changes sign, and a line on a sibling swaps too.
    {
        dil::ItemContainer parent;
        dil::Rectangle     centred, leader, follower;
        dil::Anchors       ac, af;
        fixed(centred, 20, 10);
        fixed(leader, 20, 10);
        fixed(follower, 10, 10);
        leader.x = 60;
        ac.hcenter        = line(parent, AnchorLine::HCenter);
        ac.hcenter_offset = 10;
        af.left           = line(leader, AnchorLine::Right);
        af.left_margin    = 5;
        centred.anchors  = &ac;
        follower.anchors = &af;
        parent.add(&centred);
        parent.add(&leader);
        parent.add(&follower);

        lay_out(parent, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(centred, 50, 0, 20, 10, "centre plus 10, unmirrored");
        check_rect(follower, 85, 0, 10, 10, "5 right of the leader, unmirrored");

        parent.mirror          = 1;
        parent.mirror_children = true;
        lay_out(parent, c, dil::Rect{ 0, 0, 100, 50 });
        check_rect(centred, 30, 0, 20, 10, "mirrored: centre minus 10");
        check_rect(follower, 45, 0, 10, 10, "mirrored: 5 left of the leader");
    }

    // A mirrored row runs from its right edge; layoutDirection right to left
    // and mirrored cancel out.
    {
        dil::HorizontalLayout row;
        dil::Rectangle        a, b;
        fixed(a, 20, 10);
        fixed(b, 30, 10);
        row.add(&a);
        row.add(&b);
        row.mirror = 1;
        lay_out(row, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 80, 0, 20, 10, "mirrored row: first at the right");
        check_rect(b, 50, 0, 30, 10, "second to its left");

        row.right_to_left = true;
        lay_out(row, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 0, 0, 20, 10, "right to left, mirrored: left to right again");
    }

    // A mirrored column turns its children's alignment across it over.
    {
        dil::VerticalLayout col;
        dil::Rectangle      a;
        fixed(a, 20, 10);
        a.align = dil::Align::Start;
        col.add(&a);
        col.mirror = 1;
        lay_out(col, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(a, 80, 0, 20, 10, "start is at the right");
    }

    // GridLayout right to left: the first column is the rightmost.
    {
        dil::GridLayout grid;
        dil::Rectangle  a, b;
        grid.columns = 2;
        fixed(a, 30, 10);
        fixed(b, 40, 10);
        grid.add(&a);
        grid.add(&b);
        grid.right_to_left = true;
        lay_out(grid, c, dil::Rect{ 0, 0, 70, 10 });
        check_rect(a, 40, 0, 30, 10, "first column at the right");
        check_rect(b, 0, 0, 40, 10, "second at the left");
    }

    // Positioners: a mirrored Row, a mirrored Column, a mirrored Grid.
    {
        dil::Row       row;
        dil::Rectangle a, b;
        fixed(a, 10, 10);
        fixed(b, 20, 10);
        row.add(&a);
        row.add(&b);
        row.mirror = 1;
        lay_out(row, c, dil::Rect{ 0, 0, 30, 10 });
        check_rect(a, 20, 0, 10, 10, "mirrored Row: first at the right");

        dil::Column    col;
        dil::Rectangle d;
        fixed(d, 10, 10);
        col.add(&d);
        col.mirror = 1;
        lay_out(col, c, dil::Rect{ 0, 0, 40, 10 });
        // A Column ignores mirroring: the child stays at the left.
        check_rect(d, 0, 0, 10, 10, "mirrored Column: as written, as usual");

        dil::Grid      grid;
        dil::Rectangle g0, g1;
        grid.columns = 2;
        fixed(g0, 10, 10);
        fixed(g1, 20, 10);
        grid.add(&g0);
        grid.add(&g1);
        grid.mirror = 1;
        lay_out(grid, c, dil::Rect{ 0, 0, 30, 10 });
        check_rect(g0, 20, 0, 10, 10, "mirrored Grid: first column at the right");
        check_rect(g1, 0, 0, 20, 10, "and the second at the left");
    }

    // the inheritance: an item that turns mirroring off is not mirrored itself,
    // but still hands down what was handed to it.
    {
        dil::VerticalLayout   top;
        dil::HorizontalLayout mid, inner;
        dil::Rectangle        e, c1, d1;
        top.mirror          = 1;
        top.mirror_children = true;
        mid.mirror          = 0;
        mid.h_mode = dil::SizeMode::Affine;
        mid.h_off  = 10;
        fixed(inner, 60, 10);
        fixed(e, 20, 10);
        fixed(c1, 20, 10);
        fixed(d1, 30, 10);
        inner.add(&c1);
        inner.add(&d1);
        mid.add(&inner);
        mid.add(&e);
        top.add(&mid);
        lay_out(top, c, dil::Rect{ 0, 0, 100, 10 });
        check_rect(inner, 0, 0, 60, 10, "the unmirrored row places left to right");
        check_rect(e, 60, 0, 20, 10, "its second child after the first");
        check_rect(c1, 40, 0, 20, 10, "the row inside it still inherits the mirroring");
        check_rect(d1, 10, 0, 30, 10, "and runs from its right edge");
    }
}

} // namespace
