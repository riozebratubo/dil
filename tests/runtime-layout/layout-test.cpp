// Checks v5's positioning runtime without a screen: frames are compared with
// numbers worked out by hand from the rules.
//
//   tests\runtime-layout\layout-test.ps1
//
// Everything is in px with no scale, so a number here is the number in the
// frame. Text is left out: it needs a font, and what is under test is where
// things go, not how wide a string is.
#include "dil/runtime/dil.h"

#include <math.h>
#include <stdio.h>

#include <vector>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what);
    }
}

bool near(float a, float b) { return fabsf(a - b) < 0.01f; }

void check_rect(const dil::Item& it, float x, float y, float w, float h, const char* what)
{
    ++checks;
    const dil::Rect& f = it.frame;
    if (near(f.x, x) && near(f.y, y) && near(f.w, w) && near(f.h, h))
        return;
    ++failures;
    printf("FAIL %s: got %.2f,%.2f %.2fx%.2f, want %.2f,%.2f %.2fx%.2f\n", what,
           (double)f.x, (double)f.y, (double)f.w, (double)f.h,
           (double)x, (double)y, (double)w, (double)h);
}

void check_size(dil::Size s, float w, float h, const char* what)
{
    ++checks;
    if (near(s.w, w) && near(s.h, h))
        return;
    ++failures;
    printf("FAIL %s: got %.2fx%.2f, want %.2fx%.2f\n", what, (double)s.w, (double)s.h,
           (double)w, (double)h);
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

void stage1()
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
        check(g_log == std::vector<int>({ 3, 2, 4, 1 }), "paint order by z, ties as written");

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
        check(g_log == std::vector<int>({ 1 }), "the highest z takes the tap");

        a.z = -1;
        g_log.clear();
        tap_at(item, c, 10, 10);
        check(g_log == std::vector<int>({ 4 }), "a tie goes to the later one");

        g_log.clear();
        item.render(c);
        check(g_log == std::vector<int>({ 1, 3, 2, 4 }), "a negative z paints first");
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
        check(g_log == std::vector<int>({ 7 }), "a tap outside the item, on its child");

        item.clip = true;
        g_log.clear();
        tap_at(item, c, 105, 5);
        check(g_log.empty(), "clipped, the part outside takes nothing");
    }
}

//-----------------------------------------------------------------------------
// Stage 2: anchors
//-----------------------------------------------------------------------------

void stage2()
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

#include "layout-test-stage3.inc"
#include "layout-test-stage4.inc"
#include "layout-test-stage5.inc"

} // namespace

int main()
{
    stage1();
    stage2();
    stage3();
    stage4();
    stage5();

    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
