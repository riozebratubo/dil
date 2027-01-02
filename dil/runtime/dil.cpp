// DIL device runtime: the box model, the painters, and the frame glue.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_trace.h"
#include "dil/runtime/dil_case.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_animation.h"
#include "dil/runtime/dil_toast.h"

#include "dil/render/dil_gpu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#if defined(_MSC_VER)
#include <intrin.h>   // _ReturnAddress
#endif
#include <atomic>
#include <mutex>
#include <unordered_set>

#ifdef __ANDROID__
#include <android/log.h>
#endif

#ifdef DIL_PREVIEW
#include "dil/runtime/dil_reflect.h"
// One line per pass through the box model, so the inspector can say what a frame
// cost. Compiled out of a device build with everything else the preview needs.
#define DIL_COUNT_MEASURE() (++counters().measures)
#define DIL_COUNT_ARRANGE() (++counters().arranges)
#else
#define DIL_COUNT_MEASURE() ((void)0)
#define DIL_COUNT_ARRANGE() ((void)0)
#endif

namespace dil {

// See Item's constructor (dil.h); dil_window.cpp keeps the list.
bool g_window_roots_gone = false;
void (*g_window_root_reborn)(const Item* it) = nullptr;

void window_root_check(const Item* it)
{
    if (g_window_roots_gone && g_window_root_reborn)
        g_window_root_reborn(it);
}

namespace {

// The affine form, resolved against what is on offer. An unbounded axis has no
// meaningful "available", so the fraction contributes nothing.
float affine(float frac, float off, float avail)
{
    return (bounded(avail) ? frac * avail : 0.0f) + off;
}

// A layout child's size on one axis before any room is shared out: its
// Layout.preferredWidth or preferredHeight when it gave one, else what it
// measured to -- within its minimum and maximum either way.
float preferred(const Item* it, bool horizontal, float measured)
{
    float p = measured;
    if (const LayoutAttached* L = it->layout)
    {
        const float given = horizontal ? L->pref_w : L->pref_h;
        if (given >= 0.0f)
            p = given;
    }
    return horizontal ? fit(p, it->min_w, it->max_w) : fit(p, it->min_h, it->max_h);
}

// Layout.* margins on one axis: both sides, and the one before the child.
float margins_of(const Item* it, bool horizontal)
{
    const LayoutAttached* L = it->layout;
    if (!L)
        return 0.0f;
    return horizontal ? L->margin(L->left_margin) + L->margin(L->right_margin)
                      : L->margin(L->top_margin) + L->margin(L->bottom_margin);
}

float margin_before(const Item* it, bool horizontal)
{
    const LayoutAttached* L = it->layout;
    if (!L)
        return 0.0f;
    return horizontal ? L->margin(L->left_margin) : L->margin(L->top_margin);
}

// Layout.fillWidth or fillHeight as written: 1, 0, or -1 when it was not.
int fill_of(const Item* it, bool horizontal)
{
    const LayoutAttached* L = it->layout;
    return L ? (horizontal ? L->fill_w : L->fill_h) : -1;
}

} // namespace

//-----------------------------------------------------------------------------
// Item
//-----------------------------------------------------------------------------

// What measure() answers when it has nothing kept for `con`: dil_item.cpp
// keeps it (see "Incremental layout" there).
Size Item::measure_uncached(const Ctx& c, Constraints con)
{
    DIL_COUNT_MEASURE();

    // Narrow what the content sees by our own explicit size and caps first, so
    // a Text inside a `width: 200` box wraps at 200 rather than at whatever the
    // parent happened to offer.
    // An explicit size inside an Item is kept whatever the Item's own size:
    // see Constraints::reference.
    const bool own_w = con.reference && w_mode == SizeMode::Affine;
    const bool own_h = con.reference && h_mode == SizeMode::Affine;

    Constraints inner;
    inner.min_w = 0.0f;
    inner.min_h = 0.0f;
    inner.max_w = own_w ? max_w : fminf(con.max_w, max_w);
    inner.max_h = own_h ? max_h : fminf(con.max_h, max_h);

    if (w_mode == SizeMode::Affine)
        inner.max_w = fminf(inner.max_w, affine(w_frac, w_off, con.max_w));
    if (h_mode == SizeMode::Affine)
        inner.max_h = fminf(inner.max_h, affine(h_frac, h_off, con.max_h));

    Size nat = measure_content(c, inner);
    if (implicit_w >= 0.0f) nat.w = implicit_w;
    if (implicit_h >= 0.0f) nat.h = implicit_h;

    float w;
    switch (w_mode)
    {
    case SizeMode::Affine:  w = affine(w_frac, w_off, con.max_w); break;
    case SizeMode::Content: w = nat.w; break;
    default:                w = bounded(con.max_w) ? con.max_w : nat.w; break;
    }

    float h;
    switch (h_mode)
    {
    case SizeMode::Affine:  h = affine(h_frac, h_off, con.max_h); break;
    case SizeMode::Content: h = nat.h; break;
    default:                h = bounded(con.max_h) ? con.max_h : nat.h; break;
    }

    w = fit(w, fmaxf(min_w, con.min_w), own_w ? max_w : fminf(max_w, con.max_w));
    h = fit(h, fmaxf(min_h, con.min_h), own_h ? max_h : fminf(max_h, con.max_h));

    cached_ = { w, h };
    return cached_;
}

#ifdef DIL_PREVIEW
void Item::arrange(const Ctx&, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    frame = final_rect;
}
#endif

// Item::keys_reach()'s answer for a keys_gate item; dil_nav.cpp sets it when
// the first SwipeView or StackView is built.
bool (*Item::keys_gate_fn)(const Item& holder, const Item& child) = nullptr;

void Item::hit(const Ctx&, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (laid_out() && enabled)
        hit_self(p, out);
}

void Item::hit_self(Vec2 p, std::vector<PointerHandler*>& out) const
{
    for (PointerHandler* h = handlers; h; h = h->next)
        if (h->enabled && h->contains_local(p))
            out.push_back(h);
}

//-----------------------------------------------------------------------------
// Rectangle
//-----------------------------------------------------------------------------

namespace {

// A small rounded rectangle -- a CheckBox's box, a RadioButton's ring, a
// Switch's track and thumb, a Slider's handle, a PageIndicator's dot -- on
// whole device pixels: its size rounded and its middle kept, under a plain
// translation. At 125% or 175% an 18 dp box is 22.5 px with a 2.5 px border,
// and its edges fell between pixels, anti-aliased one way on one box and the
// other way on the next: 23 px here, 24 there, a grey fringe inside one and
// a crisp top-left on the other (review 2026-11-24c). Large ones are left as
// they are, as they move by fractions (a page, a drawer, a card); so is
// anything scaled or turned, and `border.pixelAligned: false` opts out.
// Plain square rectangles already draw on whole pixels.
bool snap_panel(const Ctx& c, Rect& box, Corners& r)
{
    const Mat2D& m = c.dl->transform();
    if (!r.any() || m.a != 1.0f || m.d != 1.0f || m.b != 0.0f || m.c != 0.0f)
        return false;
    const float most = 48.0f * (c.scale > 0.0f ? c.scale : 1.0f);
    if (box.w > most && box.h > most)
        return false;
    const float w = std::max(1.0f, roundf(box.w)), h = std::max(1.0f, roundf(box.h));
    const float x = roundf(box.x + m.tx + (box.w - w) * 0.5f) - m.tx;
    const float y = roundf(box.y + m.ty + (box.h - h) * 0.5f) - m.ty;
    if (x == box.x && y == box.y && w == box.w && h == box.h)
        return false;
    // The corners grow or shrink with the box: a circle stays one.
    const float k = std::min(w, h) / std::min(box.w, box.h);
    r = Corners(r.tl * k, r.tr * k, r.br * k, r.bl * k);
    box = Rect{ x, y, w, h };
    return true;
}

} // namespace

void Panel::paint_panel(const Ctx& c) const
{
    if (frame.w <= 0.0f || frame.h <= 0.0f)
        return;

    Corners r   = corners();
    Rect    box = frame;
    if (border_aligned)
        snap_panel(c, box, r);

    // border.pixelAligned, the default: the width in whole device pixels
    // (rounded to the nearest), so one of 0.5 is a whole
    // pixel and one under half is none at all. It was
    // a half-pixel stroke faded to grey where a black line belongs.
    const float bw = border <= 0.0f ? 0.0f : border_aligned ? roundf(border) : border;

    // A border all one width, over a plain fill or none: one mesh, the fill
    // stopping where the border starts. Drawn over the whole
    // fill instead, an opaque border let the fill show through it under an
    // opacity, and stroked along its middle, one wider than its radius
    // lost the round outer corner or folded over itself inside it.
    const bool has_gradient = gradient && !gradient->stops.empty();
    // Square corners and a border of whole pixels, upright: four bars, their
    // edges as hard as a plain rectangle's are (below)
    // a rectangle that is not antialiased. Through the mesh every edge had a
    // fringe, and a box that does not start on a whole pixel -- most do not at
    // 125%, 150% or a phone's 2.625 -- drew its one-pixel border as two rows of
    // half the colour, crisp on one box and smeared on the next (review
    // 2026-11-15d). A whole number of pixels wide, the bars cover exactly
    // that many rows wherever the box is.
    const bool square = bw > 0.0f && !r.any() && border_aligned && c.dl->transform().keeps_rects();
    if (bw > 0.0f && border_color.opaque() && !has_gradient && !square && border_l < 0.0f && border_t < 0.0f &&
        border_r < 0.0f && border_b < 0.0f &&
        c.dl->add_rect_bordered(box.tl(), box.br(), r, bw, color.opaque() ? color.u32() : 0u,
                                border_color.u32()))
        return;

    // The fill stops at the border's inner edge,
    // so a translucent border shows what is behind the item, not the fill. An
    // opaque border covers the fill, and is drawn over the whole fill: no seam
    // where the two anti-aliased edges meet. Not under an opacity, which makes
    // it translucent as it is drawn.
    const bool per_side_b = border_l >= 0.0f || border_t >= 0.0f || border_r >= 0.0f || border_b >= 0.0f;
    const bool see_thru   = border_color.opaque() &&
                            ((border_color.u32() >> 24) < 0xFFu || c.dl->opacity() < 1.0f) &&
                            (bw > 0.0f || per_side_b);
    Vec2    fa = box.tl(), fb = box.br();
    Corners fr = r;
    if (see_thru)
    {
        const float il = per_side_b && border_l >= 0.0f ? border_l : bw;
        const float it = per_side_b && border_t >= 0.0f ? border_t : bw;
        const float ir = per_side_b && border_r >= 0.0f ? border_r : bw;
        const float ib = per_side_b && border_b >= 0.0f ? border_b : bw;
        fa = Vec2(fa.x + il, fa.y + it);
        fb = Vec2(fb.x - ir, fb.y - ib);
        auto in = [](float c, float by) { return c > 0.0f ? std::max(0.0f, c - by) : 0.0f; };
        fr = Corners(in(r.tl, std::max(il, it)), in(r.tr, std::max(ir, it)),
                     in(r.br, std::max(ir, ib)), in(r.bl, std::max(il, ib)));
    }
    else if (has_gradient && bw > 0.0f && !per_side_b && (border_color.u32() >> 24) == 0xFFu)
    {
        // A gradient under an opaque border, which add_rect_bordered() cannot
        // fill: stopped at the border's middle, so its anti-aliased edge is
        // under the border's opaque core. Run out to the frame, its edge and
        // the border's both half covered the outer pixels of a rounded corner,
        // and the gradient showed through there (the fill stops inside).
        const float in = std::min(bw * 0.5f, std::min(box.w, box.h) * 0.25f);
        fa = Vec2(fa.x + in, fa.y + in);
        fb = Vec2(fb.x - in, fb.y - in);
        auto less = [in](float c) { return c > 0.0f ? std::max(0.0f, c - in) : 0.0f; };
        fr = Corners(less(r.tl), less(r.tr), less(r.br), less(r.bl));
    }
    const bool fill_room = fb.x > fa.x && fb.y > fa.y;

    if (gradient && !gradient->stops.empty() && fill_room)
    {
        // Copied into a small run on the stack: the stops are separate objects
        // so that each can be bound, and the draw list wants them contiguous.
        GradientStop buf[GradientDef::kMaxStops];
        int n = 0;
        for (const GradientStopDef* s : gradient->stops)
        {
            if (!s || n >= GradientDef::kMaxStops)
                break;
            buf[n].at  = s->at;
            buf[n].col = s->color.u32();
            ++n;
        }
        sort_stops(buf, n);
        Gradient g;
        g.stops = buf;
        g.count = n;
        g.angle = gradient->angle;
        c.dl->add_rect_gradient(fa, fb, g, fr, box.tl(), box.br());
    }
    else if (color.opaque() && fill_room && !(gradient && !gradient->stops.empty()))
    {
        // A line -- a separator, an underline -- says which of its edges it
        // sits on: the one it shares with what holds it, past any holder no
        // bigger than itself that way. Drawn in whole pixels
        // (DrawList::add_rect_filled()), that is the edge it keeps.
        DrawList::Flush flush;
        if (!fr.any() && (box.w < 4.5f || box.h < 4.5f))
        {
            auto same = [](float p, float q) { return fabsf(p - q) < 0.01f; };
            if (box.h < 4.5f)
            {
                const Item* up = parent;
                for (int k = 0; k < 4 && up && same(up->frame.y, box.y) && same(up->frame.y + up->frame.h, box.y + box.h); ++k)
                    up = up->parent;
                if (up && same(up->frame.y + up->frame.h, box.y + box.h))
                    flush.y = 1;
                else if (up && same(up->frame.y, box.y))
                    flush.y = -1;
            }
            if (box.w < 4.5f)
            {
                const Item* up = parent;
                for (int k = 0; k < 4 && up && same(up->frame.x, box.x) && same(up->frame.x + up->frame.w, box.x + box.w); ++k)
                    up = up->parent;
                if (up && same(up->frame.x + up->frame.w, box.x + box.w))
                    flush.x = 1;
                else if (up && same(up->frame.x, box.x))
                    flush.x = -1;
            }
        }
        c.dl->add_rect_filled(fa, fb, color.u32(), fr, flush);
    }

    if (!border_color.opaque())
        return;

    const bool per_side = border_l >= 0.0f || border_t >= 0.0f ||
                          border_r >= 0.0f || border_b >= 0.0f;
    if (!per_side && square && bw > 0.0f)
    {
        // The four bars of one width, never past the middle of the box.
        const float    w  = std::min(bw, std::min(box.w, box.h) * 0.5f);
        const uint32_t bc = border_color.u32();
        const Vec2     tl = box.tl(), br = box.br();
        c.dl->add_rect_filled(tl, Vec2(br.x, tl.y + w), bc);
        c.dl->add_rect_filled(Vec2(tl.x, br.y - w), br, bc);
        c.dl->add_rect_filled(Vec2(tl.x, tl.y + w), Vec2(tl.x + w, br.y - w), bc);
        c.dl->add_rect_filled(Vec2(br.x - w, tl.y + w), Vec2(br.x, br.y - w), bc);
        return;
    }
    if (!per_side)
    {
        // Over a gradient: the border alone, its inner edge fading into what
        // the gradient drew.
        if (bw > 0.0f && c.dl->add_rect_bordered(box.tl(), box.br(), r, bw, 0u, border_color.u32()))
            return;
        if (bw > 0.0f)
        {
            // A border under a fringe wide, which add_rect_bordered() leaves:
            // DIL draws the border entirely inside the item. add_rect strokes
            // centred on a path it insets half a pixel itself, so another
            // (border - 1) / 2 here puts the stroke's outer edge exactly on
            // the frame -- a one-pixel border is what it always was, and a
            // thick one no longer reaches outside (where a clipping ancestor
            // shaved it, and the per-side borders below never went). Kept off
            // the middle so a border thicker than the box still draws.
            const float in = std::min(0.5f * (bw - 1.0f),
                                      std::min(0.5f * (box.w - 1.0f),
                                               0.5f * (box.h - 1.0f)));
            if (in > 0.0f)
            {
                Corners cr = r;
                if (cr.tl > 0.0f) cr.tl = std::max(0.0f, cr.tl - in);
                if (cr.tr > 0.0f) cr.tr = std::max(0.0f, cr.tr - in);
                if (cr.br > 0.0f) cr.br = std::max(0.0f, cr.br - in);
                if (cr.bl > 0.0f) cr.bl = std::max(0.0f, cr.bl - in);
                c.dl->add_rect(Vec2(box.tl().x + in, box.tl().y + in),
                               Vec2(box.br().x - in, box.br().y - in),
                               border_color.u32(), cr, bw);
            }
            else
                c.dl->add_rect(box.tl(), box.br(), border_color.u32(), r, bw);
        }
        return;
    }

    // Four bars, drawn inside the frame and meeting at the corners. dilc keeps
    // this from being asked for on a rounded rectangle, where it would not
    // follow the curve.
    const float l = border_l >= 0.0f ? border_l : (bw > 0.0f ? bw : 0.0f);
    const float t = border_t >= 0.0f ? border_t : (bw > 0.0f ? bw : 0.0f);
    const float rr = border_r >= 0.0f ? border_r : (bw > 0.0f ? bw : 0.0f);
    const float b = border_b >= 0.0f ? border_b : (bw > 0.0f ? bw : 0.0f);
    const uint32_t bc = border_color.u32();
    const Vec2 tl = box.tl(), br = box.br();

    if (t > 0.0f) c.dl->add_rect_filled(tl, Vec2(br.x, tl.y + t), bc);
    if (b > 0.0f) c.dl->add_rect_filled(Vec2(tl.x, br.y - b), br, bc);
    if (l > 0.0f) c.dl->add_rect_filled(Vec2(tl.x, tl.y + t), Vec2(tl.x + l, br.y - b), bc);
    if (rr > 0.0f) c.dl->add_rect_filled(Vec2(br.x - rr, tl.y + t), Vec2(br.x, br.y - b), bc);
}

//-----------------------------------------------------------------------------
// Transforms
//-----------------------------------------------------------------------------
//
// Paint-only: an item's frame is what layout gave it, and these turn, grow and
// fade what comes out of it. The order, which is the matrix read left to
// right: the transform list, then scale, then rotation, all about
// transformOrigin -- so rotation acts on a point first and the list last.

namespace {

Vec2 origin_of(const Rect& f, TransformOrigin o)
{
    float x = f.x, y = f.y;
    switch (o)
    {
    case TransformOrigin::TopLeft:                                    break;
    case TransformOrigin::Top:         x += f.w * 0.5f;               break;
    case TransformOrigin::TopRight:    x += f.w;                      break;
    case TransformOrigin::Left:                       y += f.h * 0.5f; break;
    case TransformOrigin::Center:      x += f.w * 0.5f; y += f.h * 0.5f; break;
    case TransformOrigin::Right:       x += f.w;        y += f.h * 0.5f; break;
    case TransformOrigin::BottomLeft:                  y += f.h;      break;
    case TransformOrigin::Bottom:      x += f.w * 0.5f; y += f.h;      break;
    case TransformOrigin::BottomRight: x += f.w;        y += f.h;      break;
    }
    return Vec2(x, y);
}

} // namespace

Mat2D Item::local_transform() const
{
    Mat2D m;   // identity

    if (transform)
    {
        // The first entry acts on a point first, so each later one is applied
        // on top: the matrix is translate(x, y) * T[n-1] * ... * T[0]
        // -- so `transform: [Rotation{}, Translate{}]` turns
        // the item and then moves it along the parent's axes.
        for (const TransformStep* s : transform->steps)
        {
            if (!s)
                continue;
            switch (s->kind)
            {
            case TransformStep::Kind::Rotation:
                // About z only; turned out of the plane is local_projective()'s.
                if (s->axis.x == 0.0f && s->axis.y == 0.0f)
                    m = Mat2D::around(Vec2(frame.x + s->ox, frame.y + s->oy),
                                      Mat2D::rotation(s->axis.z < 0.0f ? -s->angle : s->angle)) * m;
                break;
            case TransformStep::Kind::Scale:
                m = Mat2D::around(Vec2(frame.x + s->ox, frame.y + s->oy),
                                  Mat2D::scaling(s->sx, s->sy)) * m;
                break;
            case TransformStep::Kind::Translate:
                m = Mat2D::translate(s->dx, s->dy) * m;
                break;
            case TransformStep::Kind::Matrix4x4:
            {
                // Its affine part; with perspective, local_projective() has it all.
                const Matrix4x4& q = s->matrix;
                Mat2D a;
                a.a = q.m11; a.c = q.m12; a.tx = q.m14;
                a.b = q.m21; a.d = q.m22; a.ty = q.m24;
                m = Mat2D::translate(frame.x, frame.y) * a * Mat2D::translate(-frame.x, -frame.y) * m;
                break;
            }
            }
        }
    }

    if (scale != 1.0f || rotation != 0.0f)
    {
        const Vec2 o = origin_of(frame, transform_origin);
        if (scale != 1.0f)
            m = m * Mat2D::around(o, Mat2D::scaling(scale, scale));
        if (rotation != 0.0f)
            m = m * Mat2D::around(o, Mat2D::rotation(rotation));
    }
    return m;
}

namespace {

const PerspectiveOps* g_perspective = nullptr;

} // namespace

void set_perspective_ops(const PerspectiveOps* ops) { g_perspective = ops; }
const PerspectiveOps* perspective_ops() { return g_perspective; }

bool Item::projective() const
{
    return g_perspective && transform && g_perspective->is(*this);
}

Mat3 Item::local_projective() const
{
    return g_perspective ? g_perspective->local(*this) : Mat3::of(local_transform());
}

Mat2D Item::prop_transform() const
{
    Mat2D m;
    if (scale != 1.0f || rotation != 0.0f)
    {
        const Vec2 o = origin_of(frame, transform_origin);
        if (scale != 1.0f)
            m = m * Mat2D::around(o, Mat2D::scaling(scale, scale));
        if (rotation != 0.0f)
            m = m * Mat2D::around(o, Mat2D::rotation(rotation));
    }
    return m;
}

Vec2 Item::origin_point() const
{
    return origin_of(frame, transform_origin);
}

Mat2D Item::world_transform() const
{
    Mat2D m;
    for (const Item* it = this; it; it = it->parent)
        if (it->transformed())
            m = it->local_transform() * m;
    return m;
}

Rect Item::drawn(const Rect& r) const
{
    bool any = false;
    for (const Item* it = this; it && !any; it = it->parent)
        any = it->transformed();
    if (!any)
        return r;
    const Mat2D m    = world_transform();
    const Vec2  p[4] = { m.map(Vec2(r.x, r.y)), m.map(Vec2(r.x + r.w, r.y)), m.map(Vec2(r.x, r.y + r.h)),
                         m.map(Vec2(r.x + r.w, r.y + r.h)) };
    Vec2 lo = p[0], hi = p[0];
    for (const Vec2& q : p)
    {
        lo.x = q.x < lo.x ? q.x : lo.x;
        lo.y = q.y < lo.y ? q.y : lo.y;
        hi.x = q.x > hi.x ? q.x : hi.x;
        hi.y = q.y > hi.y ? q.y : hi.y;
    }
    return Rect{ lo.x, lo.y, hi.x - lo.x, hi.y - lo.y };
}

Point Item::map_to_global(const Ctx& c, float lx, float ly) const
{
    const float s = c.scale > 0.0f ? c.scale : 1.0f;
    bool        any = false;
    for (const Item* it = this; it && !any; it = it->parent)
        any = it->transformed();
    if (!any)
        return Point{ lx + (frame.x - c.bounds.x) / s, ly + (frame.y - c.bounds.y) / s };
    const Vec2 p = world_transform().map(Vec2(frame.x + lx * s, frame.y + ly * s));
    return Point{ (p.x - c.bounds.x) / s, (p.y - c.bounds.y) / s };
}

Point Item::map_from_global(const Ctx& c, float gx, float gy) const
{
    const float s = c.scale > 0.0f ? c.scale : 1.0f;
    bool        any = false;
    for (const Item* it = this; it && !any; it = it->parent)
        any = it->transformed();
    if (!any)
        return Point{ gx - (frame.x - c.bounds.x) / s, gy - (frame.y - c.bounds.y) / s };
    const Vec2 p = to_local(Vec2(gx * s + c.bounds.x, gy * s + c.bounds.y));
    return Point{ (p.x - frame.x) / s, (p.y - frame.y) / s };
}

Vec2 Item::to_local(Vec2 p) const
{
    // The common case is that nothing in the chain is transformed at all, and
    // then there is nothing to undo.
    bool any = false, proj = false;
    for (const Item* it = this; it; it = it->parent)
    {
        any  = any || it->transformed();
        proj = proj || it->projective();
    }
    if (!any)
        return p;

    if (!proj)
    {
        Mat2D inv;
        return invert(world_transform(), inv) ? inv.map(p) : p;
    }
    // In perspective: undone a level at a time, from the top.
    const Item* chain[64];
    int         n = 0;
    for (const Item* it = this; it && n < 64; it = it->parent)
        chain[n++] = it;
    for (int i = n - 1; i >= 0; --i)
    {
        const Item* it = chain[i];
        if (!it->transformed())
            continue;
        if (it->projective())
            g_perspective->unproject(*it, p);
        else
        {
            Mat2D inv;
            if (invert(it->local_transform(), inv))
                p = inv.map(p);
        }
    }
    return p;
}

// How far past the item's own bounds an effect reaches. A Gaussian is drawn to
// three sigma (kBlurReach radii), and a shadow also falls wherever it is
// offset to.
float LayerAttached::spread() const
{
    if (fx_ops)
        return fx_ops->spread(*this);
    if (effect.kind == EffectKind::Blur)
        return effect.radius * kBlurReach;
    if (effect.kind == EffectKind::Shadow)
    {
        const float ax = effect.offset_x < 0.0f ? -effect.offset_x : effect.offset_x;
        const float ay = effect.offset_y < 0.0f ? -effect.offset_y : effect.offset_y;
        return effect.radius * kBlurReach + (ax > ay ? ax : ay);
    }
    return 0.0f;
}

// "Paint caches" (P1), further down.
void paint_cache_adopt(Item& it, const Ctx& c);
void paint_note_watch(const Item& it);

// "Fast frames", further down: what render() notes of an item a fast
// animation moves.
namespace {
struct FastBlock;
}
struct FastMark
{
    FastBlock* b          = nullptr;
    size_t     cmds       = 0;
    size_t     passes     = 0;
    ClipRect   clip;
    bool       full_alpha = false;   // drawn at its own opacity 1; fast_block_end() fades it
    bool       translate  = false;   // drawn through a recording a fast frame moves (fast_translate_end())
    RecordMark rec_mark;
    Vec2       origin;
};
static bool     fast_holds(const Item* it);
static void     fast_note_hidden(const Item& it);
static FastMark fast_block_begin(const Item& it, const DrawList& dl, bool layered);
static void     fast_block_end(const Item& it, DrawList& dl, const FastMark& m);
static bool     fast_translate_end(const Item& it, DrawList& dl, const FastMark& m);
static void     fast_translate_begin(DrawList& dl, FastMark& m, Vec2 origin);

namespace {
int    g_render_depth = 0;
double g_paint_ms     = 0.0;

// Times the outermost render(): the whole tree's painting, once a frame.
struct PaintTimer
{
    std::chrono::steady_clock::time_point t0;
    bool                                  outer;
    PaintTimer() : outer(g_render_depth++ == 0)
    {
        if (outer)
            t0 = std::chrono::steady_clock::now();
    }
    ~PaintTimer()
    {
        --g_render_depth;
        if (outer)
            g_paint_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
};
} // namespace

double paint_ms_take()
{
    const double ms = g_paint_ms;
    g_paint_ms      = 0.0;
    return ms;
}

static PhaseTimes g_phases;
static int        g_layout_depth = 0;

PhaseTimes phase_times_take()
{
    const PhaseTimes t = g_phases;
    g_phases           = PhaseTimes{};
    return t;
}

double phase_clock_ms()
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

LayoutTimer::LayoutTimer() : outer(g_layout_depth++ == 0)
{
    if (outer)
        t0 = phase_clock_ms();
}

LayoutTimer::~LayoutTimer()
{
    --g_layout_depth;
    if (outer)
        g_phases.layout_ms += phase_clock_ms() - t0;
}

void phase_add_input(double ms) { g_phases.input_ms += ms; }

// The table phase_mark() adds to; null -- the default -- is off, and a mark
// then reads no clock (dilc review 2026-10-21, the user's decision).
static PhaseSteps* g_steps = nullptr;

void phase_steps_use(PhaseSteps* s) { g_steps = s; }

// A system trace (dil_trace.h) sees the build and each of its steps as
// slices, whether or not the frame log is on: "build" from phase_begin() to
// the host-after mark, each step from the mark before it to its own (named
// after the step that follows the last mark, the steps coming in order).
static int g_trace_step = -1;   // the step slice open, -1 none

static void trace_marks(int marked)
{
    if (g_trace_step < 0)
        return;
    trace::end();                               // the step that just ended
    if (marked >= kPhaseHostAfter || marked + 1 >= kPhaseCount)
    {
        trace::end();                           // the build
        g_trace_step = -1;
        return;
    }
    g_trace_step = marked + 1;
    trace::begin(phase_name(g_trace_step));
}

void phase_begin()
{
    if (g_trace_step >= 0)
    {
        trace::end();
        trace::end();   // a build left open (no host-after mark): closed now
        g_trace_step = -1;
    }
    if (trace::enabled())
    {
        trace::begin("build");
        trace::begin(phase_name(kPhaseHostBefore));
        g_trace_step = kPhaseHostBefore;
    }
    if (!g_steps)
        return;
    g_steps->last = phase_clock_ms();
    ++g_steps->builds;
}

void phase_mark(int k)
{
    trace_marks(k);
    if (!g_steps)
        return;
    const double t = phase_clock_ms();
    if (k >= 0 && k < kPhaseCount)
        g_steps->ms[k] += t - g_steps->last;
    g_steps->last = t;
}

const char* phase_name(int k)
{
    static const char* const names[kPhaseCount] = { "host-before", "deferred", "anims", "input", "sync",
                                                    "changed", "tick", "geo", "later", "render", "end",
                                                    "host-after" };
    return k >= 0 && k < kPhaseCount ? names[k] : "?";
}

PhaseSteps phase_steps_take(PhaseSteps& s)
{
    PhaseSteps out = s;
    s              = PhaseSteps{};
    s.last         = out.last;
    return out;
}

namespace {

// How many layers being painted into are drawn back turned, scaled or
// projected (their own transform or one in force where they began): inside
// one, the coordinates are not the display's, even where no transform is in
// force within it.
int g_bent_layers = 0;

struct BentLayer
{
    bool on = false;
    void begin() { on = true; ++g_bent_layers; }
    ~BentLayer()
    {
        if (on)
            --g_bent_layers;
    }
};

} // namespace

// Above 0 while a ShaderEffectSource draws its source: an item it hides
// (LayerAttached::drawn_elsewhere) is drawn then and only then (dil_effects.cpp).
int g_source_draws = 0;

void Item::render(const Ctx& c)
{
    const PaintTimer paint_timer;
    // Hidden where it is by a ShaderEffectSource that shows it (hideSource).
    if (layer && layer->drawn_elsewhere && g_source_draws == 0)
        return;
    // Nothing at all is drawn at opacity 0 -- not even the empty
    // vertices a faded veil would write, which cost a command of their own
    // inside a clip. Pictures still load: an Image asks for its picture as it
    // ticks and measures, not only as it paints. A layer a ShaderEffect
    // samples is drawn whatever its own opacity: the effect shows it.
    if (c.dl && opacity <= 0.0f && !(layer && layer->texture_source))
    {
        if (fast_target_)
            fast_note_hidden(*this);
        return;
    }
    // ...and nothing at a scale or rotation that is not a number (review
    // 2026-11-14: `scale: width / natural` while natural is still 0). Every
    // vertex under it came out NaN, and so did the clip rectangles its
    // children pushed, which a backend turns into a scissor by a cast.
    if (c.dl && !(scale - scale == 0.0f && rotation - rotation == 0.0f))
    {
        if (fast_target_)
            fast_note_hidden(*this);
        return;
    }

    // Only the pushing needs a draw list. A host with none -- the layout tests
    // -- still paints, exactly as it did before there was anything to push.
    const bool proj = c.dl && projective();
    bool layered    = c.dl && layer && frame.w > 0.0f && frame.h > 0.0f &&
                      (layer->enabled || layer->shader || layer->forces_layer() || proj);

    // A Rectangle whose layer would only cast a shadow (dil_rect_shadow.cpp):
    // the shadow is worked out per pixel under it, and there is no layer.
    const bool box_shadow = layered && !proj && layer->box_shadow && layer->box_shadow->fits(*this, c);
    if (box_shadow)
        layered = false;

    // Opacity applies to the group rather than to each vertex when there is a
    // layer, so it is handed to end_layer() instead of pushed; so is the
    // item's own transform, which then turns the finished picture.
    const bool fade = c.dl && opacity < 1.0f && !layered;
    const bool turn = c.dl && transformed() && !layered;

    // Something a fast animation moves: where its drawing goes, for the fast
    // frames that follow (see "Fast frames" below).
    FastMark fast_mark;
    if (fast_target_ && c.dl)
        fast_mark = fast_block_begin(*this, *c.dl, layered);

    int pass = -1;
    BentLayer bent;
    if (layered)
    {
        // The box the layer covers: the item's frame, grown by however far the
        // effect reaches past it, and clamped to the display so that a shadow
        // near an edge does not ask for a texture off the screen.
        const float pad = layer->spread();
        ClipRect box{ frame.x - pad, frame.y - pad,
                      frame.x + frame.w + pad, frame.y + frame.h + pad };

        // layer.sourceRect: the part of the item, in its own
        // dp, that goes into the texture instead of its frame.
        // Drawn back stretched over the frame (layer_back()), so it is never
        // cut to the display below: that would stretch what is left of it.
        const Rect& sr     = layer->source_rect;
        const bool  source = sr.w > 0.0f && sr.h > 0.0f;
        if (source)
            box = ClipRect{ frame.x + sr.x * c.scale, frame.y + sr.y * c.scale,
                            frame.x + (sr.x + sr.w) * c.scale, frame.y + (sr.y + sr.h) * c.scale };

        // Only when nothing turns or scales what is drawn: then the item's
        // coordinates are the display's, and a box beyond its edges is
        // texture nobody sees. Under a transform they are not, and the box
        // is kept whole -- the item's own included, which end_layer() applies
        // to the finished picture, and any applied to a layer this one is
        // drawn into.
        const bool flat = c.dl->transform_flat() && g_bent_layers == 0 && !transformed() && !proj;
        if (!flat)
            bent.begin();
        box = fit_layer_box(*layer, box, flat, source);

        // More than the backend's one effect: layers nested
        // inside each other, which dil_effects.cpp opens, paints and closes.
        if (layer->fx_ops)
        {
            layer->fx_ops->render(*this, c, box, flat);
            return;
        }

        // layer.textureSize, in pixels, and layer.mipmap. A layer a
        // ShaderEffect samples is detached -- drawn ahead of
        // everything -- and tagged with this item, which is how it names it.
        // Named by the item, so the backend finds last frame's texture for
        // it whatever else opened a layer ahead of it this frame.
        pass = c.dl->begin_layer(box, (int)(layer->texture_size.w + 0.5f),
                                 (int)(layer->texture_size.h + 0.5f), layer->mipmap,
                                 layer->texture_source, this);
        if (layer->texture_source)
            c.dl->tag_pass(this, pass);
    }

    // A target a fast animation fades is drawn at its own opacity 1, and
    // faded once drawn (fast_block_end()).
    const bool fade_now = fade && !fast_mark.full_alpha;
    if (fade_now)
        c.dl->push_opacity(opacity);
    if (turn)
        c.dl->push_transform(local_transform());
    if (box_shadow)
        layer->box_shadow->draw(*this, c);

    // P1: a container whose drawing held still two renders running gets a
    // cache of its own (PaintCacheOps::adopt), unless one is there already
    // -- dilc's, for a static subtree.
    // A target a fast animation translates (a page sliding): drawn through
    // a recording, which the fast frames that follow move in place.
    if (fast_mark.translate)
    {
        fast_translate_begin(*c.dl, fast_mark,
                             Vec2(frame.x + c.dl->transform().tx, frame.y + c.dl->transform().ty));
        if (paint_cache)
            paint_through_cache(c);
        else
        {
            if (paint_watch_)
                paint_note_watch(*this);
            paint(c);
        }
        if (!fast_translate_end(*this, *c.dl, fast_mark))
        {
            // It drew what a recording cannot carry: drawn the ordinary way.
            if (paint_watch_)
                paint_note_watch(*this);
            paint(c);
        }
    }
    else
    {
        if (!paint_cache && c.dl && !layered)
            paint_cache_adopt(*this, c);
        if (paint_cache && c.dl && !layered)
            paint_through_cache(c);
        else
        {
            if (paint_watch_)
                paint_note_watch(*this);
            paint(c);
        }
    }

    if (turn)
        c.dl->pop_transform();
    if (fade_now)
        c.dl->pop_opacity();

    if (layered)
    {
        // The lengths in the effect are already framebuffer pixels: they are
        // lengths, so dilc scaled them from dp where the binding was
        // evaluated, as it does every other one.
        EffectParams fx = layer->effect;

        // A ShaderEffect wins over `layer.effect`: it is the more specific of
        // the two and writing both is already an error in dilc.
        // Its program, numbers and textures: dil_shader_effect.cpp's.
        if (layer->shader && !layer->shader->fragment.empty() && layer->shader->apply)
            layer->shader->apply(*layer->shader, c, fx);
        LayerBack back = layer_back(*this);
        // In perspective: through the projective map, as a grid.
        if (proj)
        {
            const Mat3 m = local_projective();
            back.proj    = &m;
            back.grid    = g_perspective->grid;
            c.dl->end_layer(pass, fx, opacity, nullptr, &back);
        }
        else if (transformed())
        {
            const Mat2D own = local_transform();
            c.dl->end_layer(pass, fx, opacity, &own, &back);
        }
        else
        {
            c.dl->end_layer(pass, fx, opacity, nullptr, &back);
        }
    }

    if (fast_mark.b && !fast_mark.translate)
        fast_block_end(*this, *c.dl, fast_mark);
}

ClipRect fit_layer_box(const LayerAttached& l, ClipRect box, bool flat, bool source)
{
    if (!flat || l.texture_source || source)
        return box;
    const Rect d = display();
    if (box.x0 < d.x)           box.x0 = d.x;
    if (box.y0 < d.y)           box.y0 = d.y;
    if (box.x1 > d.x + d.w)     box.x1 = d.x + d.w;
    if (box.y1 > d.y + d.h)     box.y1 = d.y + d.h;
    // On whole pixels: a layer half a pixel off is resampled between its
    // texels as it is drawn back, and a crisp line in it comes out as two
    // grey ones.
    if (!l.shader && l.texture_size.w <= 0.0f && l.texture_size.h <= 0.0f)
    {
        box.x0 = floorf(box.x0);
        box.y0 = floorf(box.y0);
        box.x1 = ceilf(box.x1);
        box.y1 = ceilf(box.y1);
    }
    return box;
}

ClipRect fit_paint_layer_box(const DrawList& dl, ClipRect box)
{
    if (!dl.transform_flat() || g_bent_layers != 0)
        return box;
    const Rect d = display();
    box.x0 = floorf(fmaxf(box.x0, d.x));
    box.y0 = floorf(fmaxf(box.y0, d.y));
    box.x1 = ceilf(fminf(box.x1, d.x + d.w));
    box.y1 = ceilf(fminf(box.y1, d.y + d.h));
    return box;
}

LayerBack layer_back(const Item& it)
{
    const LayerAttached& l = *it.layer;
    // How it is drawn back: layer.smooth and layer.mipmap.
    LayerBack back;
    back.sampler = !l.smooth ? Sampler::Nearest : l.mipmap ? Sampler::Mipmap : Sampler::Linear;
    back.blend   = l.blend;
    back.hide    = l.texture_source && l.hide_source;
    // layer.sourceRect: that part of the item, squeezed or stretched over its
    // frame (the layer is the item's size).
    if (l.source_rect.w > 0.0f && l.source_rect.h > 0.0f)
        back.over = ClipRect{ it.frame.x, it.frame.y, it.frame.x + it.frame.w, it.frame.y + it.frame.h };
    // clipRadius: round corners on the frame, each its own or the one.
    const float r = l.clip_radius;
    auto corner = [r](float own) { return own >= 0.0f ? own : r; };
    back.radii = Corners(corner(l.clip_tl), corner(l.clip_tr), corner(l.clip_br), corner(l.clip_bl));
    if (back.radii.any())
    {
        const Rect& f = it.frame;
        back.round_clip = true;
        back.clip       = ClipRect{ f.x, f.y, f.x + f.w, f.y + f.h };
    }
    return back;
}

//-----------------------------------------------------------------------------
// Static subtrees
//-----------------------------------------------------------------------------
//
// dilc marks the top of every subtree it can prove static: nothing inside is
// bound, animated, stateful, handled, a picture or a layer, so what it draws
// can only change with where layout puts it, what scale lengths come out at,
// how transparent it is drawn, and which fonts there are. Those are the key.
// While the key holds, the subtree is not painted at all -- no text is laid
// out, nothing tessellated -- and its recording is copied into the draw list,
// moved to wherever the subtree is now. Scrolling moves it and costs nothing
// more, since the key is relative to the subtree's own corner.

namespace {

uint32_t           g_epoch = 0;
PaintCacheCounters g_counters;

// The layout of everything under `it`, relative to `origin`, as the key holds
// it: whether each is drawn at all, where, how big, which way it reads, and
// how it is stacked, faded and turned -- everything a binding dilc let
// through can change.
void geometry_key(const Item& it, Vec2 origin, std::vector<float>& key)
{
    const std::vector<Item*>* kids = it.child_list();
    if (!kids)
        return;
    key.push_back((float)kids->size());
    for (const Item* k : *kids)
    {
        const bool drawn = k->laid_out() && it.shows(k);
        key.push_back(drawn ? 1.0f : 0.0f);
        if (!drawn)
            continue;
        key.push_back(k->frame.x - origin.x);
        key.push_back(k->frame.y - origin.y);
        key.push_back(k->frame.w);
        key.push_back(k->frame.h);
        key.push_back(k->mirrored() ? 1.0f : 0.0f);
        key.push_back(k->z);
        key.push_back(k->opacity);
        key.push_back(k->rotation);
        key.push_back(k->scale);
        geometry_key(*k, origin, key);
    }
}

} // namespace

static bool g_caching = true;

// Every cache's recording is in the total while the cache lives. Only caches
// an item made itself used to be taken out: a delegate copy with a static
// subtree left what it recorded counted for good, and the total, once past
// kBudget, stopped any container earning a cache again.
PaintCache::~PaintCache() { g_counters.bytes -= rec.bytes(); }

void invalidate_paint_caches() { ++g_epoch; }

void set_paint_caching(bool on) { g_caching = on; }

PaintCacheCounters paint_cache_counters() { return g_counters; }

void reset_paint_cache_counters()
{
    const size_t bytes = g_counters.bytes;
    g_counters         = PaintCacheCounters{};
    g_counters.bytes   = bytes;
}

//-----------------------------------------------------------------------------
// Paint caches (P1)
//-----------------------------------------------------------------------------
//
// Any subtree, not only a static one, is drawn from a recording while what it
// draws has not changed. "Has not changed" is the item's paint stamp: every
// write generated code makes to a property that is drawn calls repaint() on
// the element (dilc's paint marks), and so do relayout(), rearrange() and a
// move inside what holds an item (arrange_to). Each walks to the root,
// stamping as it goes, so a recording made at one stamp of its item holds
// while the stamp does -- together with what the whole frame draws it under:
// the scale, the opacity, the fonts and the atlas, its size and direction.
//
// What no generated write can see -- an editor's caret blinking, a picture
// landing, a canvas's ops -- its item answers through paint_sig(), and a
// recording keeps the signature of every such item it holds ("watchers").
// Watched items are kept in a set of the living, so a recording never asks an
// item that has gone.
//
// dilc still marks the static subtrees, which start with a cache; any other
// container gets one once it has drawn the same twice running, and lets go of
// it the first time it no longer holds: painted the ordinary way, it earns one
// back by drawing the same twice running again. Made again straight away, every
// cache around a subtree that starts changing -- a grid starting to scroll
// under a screen of nested full-size containers -- copied all of it again, one
// level after another and for frames running: 8 levels of a 30,000-vertex
// grid were 30-40 ms frames on a phone's small cores (Perfetto, with the
// "record WxH" slices). Recordings are capped in size and in total.
//
// P2: a valid recording wholly outside the clip is not even copied.
//
// The check (set_paint_check()) paints every replay afresh as well and
// compares: what a missing mark looks like. The kill switch
// (set_dynamic_paint_caching(false)) goes back to static subtrees keyed by
// their layout.

namespace {

bool g_dynamic    = true;
bool g_paint_test = false;
std::vector<PaintMismatch> g_paint_bad;

constexpr size_t kMaxRecordingVerts = 32768;            // a bigger subtree is painted
constexpr size_t kBudget            = (size_t)64 << 20;  // bytes, every recording together

// The items whose drawing has state of their own, while they live.
std::unordered_set<const Item*>& watched()
{
    static std::unordered_set<const Item*> s;
    return s;
}

// The recordings being made right now, innermost last: what a watched item
// painted while they record is added to the innermost, and each one hands
// its list on to the next out when it ends.
using WatchList = std::vector<std::pair<const Item*, uint64_t>>;
std::vector<WatchList*>& recording()
{
    static std::vector<WatchList*> s;
    return s;
}

bool watchers_hold(const PaintCache& pc)
{
    for (const auto& w : pc.watch)
        if (!watched().count(w.first) || w.first->paint_sig() != w.second)
            return false;
    return true;
}

#ifdef DIL_SOFT
// The software renderer's recording holds items (dil_draw.h), each with a box
// of its own, and vertices only for what is still a mesh.
ClipRect extent(const DrawRecording& r)
{
    ClipRect b;
    bool     any = false;
    auto     add = [&](float x0, float y0, float x1, float y1) {
        if (!any)
        {
            b   = ClipRect{ x0, y0, x1, y1 };
            any = true;
            return;
        }
        b.x0 = x0 < b.x0 ? x0 : b.x0;
        b.y0 = y0 < b.y0 ? y0 : b.y0;
        b.x1 = x1 > b.x1 ? x1 : b.x1;
        b.y1 = y1 > b.y1 ? y1 : b.y1;
    };
    for (const DrawVert& v : r.vtx)
        add(v.pos.x, v.pos.y, v.pos.x, v.pos.y);
    for (const ItemRect& s : r.rects)
        add(s.x0, s.y0, s.x1, s.y1);
    for (const ItemQuad& q : r.quads)
        add(q.x0, q.y0, q.x1, q.y1);
    for (const ItemShape& s : r.shapes)
        add(s.x0, s.y0, s.x1, s.y1);
    return b;
}

// Item for item, positions to a 256th of a pixel as the vertices' are below.
bool same_items(const DrawRecording& a, const DrawRecording& b)
{
    const auto near_ = [](float x, float y) { return fabsf(x - y) <= 1.0f / 256.0f; };
    if (a.rects.size() != b.rects.size() || a.quads.size() != b.quads.size() || a.shapes.size() != b.shapes.size() ||
        a.points.size() != b.points.size() || a.brushes.size() != b.brushes.size() || a.stops.size() != b.stops.size())
        return false;
    for (size_t i = 0; i < a.rects.size(); ++i)
    {
        const ItemRect& x = a.rects[i];
        const ItemRect& y = b.rects[i];
        if (!near_(x.x0, y.x0) || !near_(x.y0, y.y0) || !near_(x.x1, y.x1) || !near_(x.y1, y.y1) || x.col != y.col)
            return false;
    }
    for (size_t i = 0; i < a.quads.size(); ++i)
    {
        const ItemQuad& x = a.quads[i];
        const ItemQuad& y = b.quads[i];
        if (!near_(x.x0, y.x0) || !near_(x.y0, y.y0) || !near_(x.x1, y.x1) || !near_(x.y1, y.y1) || x.u0 != y.u0 ||
            x.v0 != y.v0 || x.u1 != y.u1 || x.v1 != y.v1 || x.col != y.col)
            return false;
    }
    for (size_t i = 0; i < a.shapes.size(); ++i)
    {
        const ItemShape& x = a.shapes[i];
        const ItemShape& y = b.shapes[i];
        if (x.kind != y.kind || x.even_odd != y.even_odd || x.col != y.col || (x.brush < 0) != (y.brush < 0) || !near_(x.x0, y.x0) ||
            !near_(x.y0, y.y0) || !near_(x.x1, y.x1) || !near_(x.y1, y.y1) || x.border != y.border ||
            x.border_col != y.border_col || x.count != y.count || memcmp(x.r, y.r, sizeof x.r) != 0)
            return false;
    }
    for (size_t i = 0; i < a.points.size(); ++i)
        if (!near_(a.points[i].x, b.points[i].x) || !near_(a.points[i].y, b.points[i].y))
            return false;
    for (size_t i = 0; i < a.stops.size(); ++i)
        if (a.stops[i].at != b.stops[i].at || a.stops[i].col != b.stops[i].col)
            return false;
    return true;
}
#else
ClipRect extent(const DrawRecording& r)
{
    if (r.vtx.empty())
        return ClipRect{};
    ClipRect b{ r.vtx[0].pos.x, r.vtx[0].pos.y, r.vtx[0].pos.x, r.vtx[0].pos.y };
    for (const DrawVert& v : r.vtx)
    {
        b.x0 = v.pos.x < b.x0 ? v.pos.x : b.x0;
        b.y0 = v.pos.y < b.y0 ? v.pos.y : b.y0;
        b.x1 = v.pos.x > b.x1 ? v.pos.x : b.x1;
        b.y1 = v.pos.y > b.y1 ? v.pos.y : b.y1;
    }
    return b;
}
#endif

bool same_recording(const DrawRecording& a, const DrawRecording& b)
{
    if (a.vtx.size() != b.vtx.size() || a.idx.size() != b.idx.size())
        return false;
#ifdef DIL_SOFT
    if (!same_items(a, b))
        return false;
#endif
    if (memcmp(a.idx.data(), b.idx.data(), a.idx.size() * sizeof(DrawIdx)) != 0)
        return false;
    // Positions to a 256th of a pixel: kept relative to a corner that moved by
    // whole pixels, a coordinate a few thousand pixels out rounds its last
    // bits differently, which no one can see.
    for (size_t i = 0; i < a.vtx.size(); ++i)
    {
        const DrawVert& x = a.vtx[i];
        const DrawVert& y = b.vtx[i];
        if (fabsf(x.pos.x - y.pos.x) > 1.0f / 256.0f || fabsf(x.pos.y - y.pos.y) > 1.0f / 256.0f ||
            x.uv.x != y.uv.x || x.uv.y != y.uv.y || x.col != y.col)
            return false;
    }
    // Run by run, but one run cut in two with nothing changing between the
    // halves is the same drawing: a subtree replayed from its own recording
    // starts a run where painting it went on in the one before, so the same
    // tab bar came out as 3 runs one frame and 4 the next, and the check
    // reported every such frame (review 2026-11-11c). Compared as the runs are
    // once neighbours of one state are joined.
    auto same_state = [](const DrawRecording::Run& x, const DrawRecording::Run& y) {
        return x.own_clip == y.own_clip && x.tex == y.tex && x.sampler == y.sampler && x.blend == y.blend &&
#ifdef DIL_SOFT
               x.kind == y.kind &&
#endif
               (!x.own_clip || (x.clip.x0 == y.clip.x0 && x.clip.y0 == y.clip.y0 && x.clip.x1 == y.clip.x1 &&
                                x.clip.y1 == y.clip.y1));
    };
    auto joins = [&](const DrawRecording::Run& x, const DrawRecording::Run& y) {
        return x.variant == Variant::None && y.variant == Variant::None && same_state(x, y);
    };
    size_t   i = 0, j = 0;
    uint32_t left_a = 0, left_b = 0;   // what is left of the joined run each side is in
    const DrawRecording::Run* ra = nullptr;
    const DrawRecording::Run* rb = nullptr;
    for (;;)
    {
        if (left_a == 0)
        {
            if (i == a.runs.size())
                break;
            ra     = &a.runs[i];
            left_a = a.runs[i++].count;
            while (i < a.runs.size() && joins(*ra, a.runs[i]))
                left_a += a.runs[i++].count;
        }
        if (left_b == 0)
        {
            if (j == b.runs.size())
                break;
            rb     = &b.runs[j];
            left_b = b.runs[j++].count;
            while (j < b.runs.size() && joins(*rb, b.runs[j]))
                left_b += b.runs[j++].count;
        }
        if (left_a != left_b || !same_state(*ra, *rb))
            return false;
        left_a = left_b = 0;
    }
    return left_a == 0 && left_b == 0 && i == a.runs.size() && j == b.runs.size();
}

} // namespace

struct PaintCacheOps
{
    // A container that drew the same twice running is worth a cache.
    static void adopt(Item& it, const Ctx& c)
    {
        (void)c;
        if (!g_dynamic || !g_caching)
            return;
        const std::vector<Item*>* kids = it.child_list();
        if (!kids || kids->empty())
            return;
        if (fast_holds(&it))
        {
            it.paint_clean_ = 0;   // what it holds moves without marking it
            return;
        }
        if (it.paint_stamp_ != it.paint_seen_)
        {
            it.paint_seen_  = it.paint_stamp_;
            it.paint_clean_ = 0;
            return;
        }
        if (it.paint_clean_ < 255)
            ++it.paint_clean_;
        // Two frames the same; after caches that went unreplayed, twice as
        // many each time, up to 64 -- a list scrolling for seconds made one
        // for every container around it each third frame, copied and thrown
        // away (8,000 vertices a frame on an app's grid).
        const unsigned need = 2u << (it.paint_drops_ < 5 ? it.paint_drops_ : 5);
        if (it.paint_clean_ < need || g_counters.bytes > kBudget)
            return;
        it.own_cache_  = new PaintCache();
        it.paint_cache = it.own_cache_;
    }

    // A cache of its own that no longer holds: dropped, and earned back by
    // drawing the same twice running.
    static void drop(Item& it)
    {
        if (!it.own_cache_)
            return;
        if (it.paint_drops_ < 255)
            ++it.paint_drops_;
        if (it.paint_cache == it.own_cache_)
            it.paint_cache = nullptr;
        delete it.own_cache_;
        it.own_cache_   = nullptr;
        it.paint_clean_ = 0;
        it.paint_seen_  = it.paint_stamp_;
    }

    // Only into the innermost recording: a finished recording hands its
    // whole list to the one around it (note_watch_list after its pop), so
    // every recording still ends up with each watched item under it once.
    // Noted into every recording on the stack as well, an item came out
    // twice per level of nesting -- 2^depth entries, gigabytes on a deep tree.
    static void note_watch(const Item& it)
    {
        if (recording().empty())
            return;
        recording().back()->push_back({ &it, it.paint_sig() });
    }

    static void note_watch_list(const WatchList& list)
    {
        if (recording().empty() || list.empty())
            return;
        WatchList& w = *recording().back();
        w.insert(w.end(), list.begin(), list.end());
    }
};

void paint_cache_adopt(Item& it, const Ctx& c) { PaintCacheOps::adopt(it, c); }

uint64_t paint_sig_volatile()
{
    static uint64_t n = 0;
    return paint_mix(frame_serial(), ++n);
}
void paint_note_watch(const Item& it) { PaintCacheOps::note_watch(it); }

void Item::watch_paint()
{
    paint_watch_ = true;
    watched().insert(this);
}

void paint_forget(Item* it)
{
    if (it->paint_watch_)
        watched().erase(it);
    PaintCacheOps::drop(*it);
}

void repaint_all()
{
    ++g_epoch;
    ++g_counters.epochs;
}

void set_dynamic_paint_caching(bool on)
{
    g_dynamic = on;
    ++g_epoch;
}
bool dynamic_paint_caching() { return g_dynamic; }

void set_paint_check(bool on) { g_paint_test = on; }
bool paint_check() { return g_paint_test; }
const std::vector<PaintMismatch>& paint_mismatches() { return g_paint_bad; }
void clear_paint_mismatches() { g_paint_bad.clear(); }

// A recording could not be made (a layer under it) or was too big: painted
// the ordinary way for a while -- a second, then twice that each time again,
// up to about a minute -- and then tried once more.
static void refuse(PaintCache& pc)
{
    pc.disabled = true;
    pc.retry_at = frame_serial() + (60ull << (pc.refusals < 6 ? pc.refusals : 6));
    if (pc.refusals < 255)
        ++pc.refusals;
}

void Item::paint_through_cache(const Ctx& c)
{
    PaintCache& pc = *paint_cache;
    DrawList&   dl = *c.dl;

    // Holding something a fast animation moves: painted, never recorded, so
    // its vertices are drawn where a fast frame looks for them.
    if (fast_holds(this))
    {
        if (paint_watch_)
            PaintCacheOps::note_watch(*this);
        paint(c);
        return;
    }

    // Under a rotation or a scale a recording would have to be transformed,
    // and then it is no cheaper than painting.
    if (pc.disabled && frame_serial() >= pc.retry_at)
        pc.disabled = false;   // tried again: see PaintCache::retry_at
    if (!g_caching || pc.disabled || !dl.transform_translation_only())
    {
        if (paint_watch_)
            PaintCacheOps::note_watch(*this);
        paint(c);
        return;
    }

    const Vec2 corner = frame.tl();
    const Vec2 origin(corner.x + dl.transform().tx, corner.y + dl.transform().ty);

    if (g_dynamic)
    {
        // Text lands on whole pixels of where it is drawn: at another
        // fraction of a pixel the same subtree draws differently.
        const float fx = origin.x - font::snap_down(origin.x), fy = origin.y - font::snap_down(origin.y);
        const bool holds = pc.valid && pc.stamp == paint_stamp_ && pc.epoch == g_epoch &&
                           pc.fx == fx && pc.fy == fy &&
                           pc.font_gen == font::generation() && pc.atlas == font::atlas_epoch() &&
                           pc.gfx == graphics_generation() && pc.scale == c.scale && pc.px == c.px &&
                           pc.opacity == dl.opacity() && pc.w == frame.w && pc.h == frame.h &&
                           pc.mirrored == mirrored() && watchers_hold(pc);
        if (holds)
        {
            if (own_cache_ == &pc)
                paint_drops_ = 0;   // it was worth making
            // What an enclosing recording holds of it, it holds of these.
            PaintCacheOps::note_watch_list(pc.watch);
            // P2: nothing of it inside the clip, nothing to copy. Not while
            // an enclosing recording is being made: that one holds its whole
            // subtree, whatever is culled now, so a replay of it is what
            // painting it draws (--check-paint compares them).
            const ClipRect cl = dl.clip();
            if (recording().empty() &&
                (pc.bounds.x1 + origin.x <= cl.x0 || pc.bounds.x0 + origin.x >= cl.x1 ||
                 pc.bounds.y1 + origin.y <= cl.y0 || pc.bounds.y0 + origin.y >= cl.y1))
            {
                ++g_counters.culled;
                return;
            }
            if (g_paint_test)
            {
                // The check: drawn afresh as well; a difference is a mark
                // something should have made, and the fresh drawing wins.
                static DrawRecording fresh;
                WatchList            scratch;
                recording().push_back(&scratch);
                const RecordMark m = dl.record_begin();
                paint(c);
                const bool ok = dl.record_end(m, origin, fresh);
                recording().pop_back();
                if (ok && !same_recording(fresh, pc.rec))
                {
                    // DIL_PAINT_CHECK_DUMP=1: where the two first differ.
                    static const bool dump = getenv("DIL_PAINT_CHECK_DUMP") != nullptr;
                    if (dump)
                    {
                        const size_t n = fresh.vtx.size() < pc.rec.vtx.size() ? fresh.vtx.size() : pc.rec.vtx.size();
                        for (size_t i = 0; i < n; ++i)
                        {
                            const DrawVert& a = pc.rec.vtx[i];
                            const DrawVert& b = fresh.vtx[i];
                            if (fabsf(a.pos.x - b.pos.x) > 1.0f / 256.0f || fabsf(a.pos.y - b.pos.y) > 1.0f / 256.0f ||
                                a.uv.x != b.uv.x || a.uv.y != b.uv.y || a.col != b.col)
                            {
                                fprintf(stderr,
                                        "paint check: vertex %zu: kept (%.4f,%.4f uv %.5f,%.5f %08x) fresh (%.4f,%.4f uv "
                                        "%.5f,%.5f %08x)\n",
                                        i, (double)a.pos.x, (double)a.pos.y, (double)a.uv.x, (double)a.uv.y, a.col,
                                        (double)b.pos.x, (double)b.pos.y, (double)b.uv.x, (double)b.uv.y, b.col);
                                break;
                            }
                        }
                        if (fresh.runs.size() != pc.rec.runs.size() || fresh.idx.size() != pc.rec.idx.size())
                        {
                            fprintf(stderr, "paint check: kept %zu runs %zu indices, fresh %zu runs %zu indices\n",
                                    pc.rec.runs.size(), pc.rec.idx.size(), fresh.runs.size(), fresh.idx.size());
                            // Every run of both: which state made the one that has no partner.
                            for (int side = 0; side < 2; ++side)
                                for (const DrawRecording::Run& r : (side ? fresh : pc.rec).runs)
                                    fprintf(stderr,
                                            "paint check:   %s run: count %u tex %u sampler %d blend %d variant %d vp %d "
                                            "clip %d (%.2f,%.2f %.2f,%.2f)\n",
                                            side ? "fresh" : "kept", r.count, r.tex, (int)r.sampler, (int)r.blend,
                                            (int)r.variant, (int)r.vp, (int)r.own_clip, (double)r.clip.x0,
                                            (double)r.clip.y0, (double)r.clip.x1, (double)r.clip.y1);
                        }
                        for (size_t i = 0; i < fresh.runs.size() && i < pc.rec.runs.size(); ++i)
                        {
                            const DrawRecording::Run& was = pc.rec.runs[i];
                            const DrawRecording::Run& now_run = fresh.runs[i];
                            if (was.tex != now_run.tex || was.count != now_run.count || was.own_clip != now_run.own_clip ||
                                was.clip.x0 != now_run.clip.x0 || was.clip.y0 != now_run.clip.y0 || was.clip.x1 != now_run.clip.x1 ||
                                was.clip.y1 != now_run.clip.y1 || was.sampler != now_run.sampler || was.blend != now_run.blend)
                            {
                                fprintf(stderr,
                                        "paint check: run %zu: kept tex %u count %u clip %d (%.3f,%.3f %.3f,%.3f), fresh "
                                        "tex %u count %u clip %d (%.3f,%.3f %.3f,%.3f)\n",
                                        i, was.tex, was.count, (int)was.own_clip, (double)was.clip.x0, (double)was.clip.y0,
                                        (double)was.clip.x1, (double)was.clip.y1, now_run.tex, now_run.count, (int)now_run.own_clip,
                                        (double)now_run.clip.x0, (double)now_run.clip.y0, (double)now_run.clip.x1, (double)now_run.clip.y1);
                                break;
                            }
                        }
                        for (size_t i = 0; i < fresh.idx.size() && i < pc.rec.idx.size(); ++i)
                            if (fresh.idx[i] != pc.rec.idx[i])
                            {
                                fprintf(stderr, "paint check: index %zu: kept %u, fresh %u\n", i, pc.rec.idx[i],
                                        fresh.idx[i]);
                                break;
                            }
                    }
                    if (g_paint_bad.size() < 512)
                        g_paint_bad.push_back(PaintMismatch{ this, pc.rec.vtx.size(), fresh.vtx.size() });
                    g_counters.bytes -= pc.rec.bytes();
                    pc.rec = fresh;
                    g_counters.bytes += pc.rec.bytes();
                    pc.bounds = extent(pc.rec);
                }
            }
            dl.replay(pc.rec, origin);
            ++g_counters.replayed;
            return;
        }

        // Why, for the counters.
        if (pc.valid)
        {
            if (pc.stamp != paint_stamp_)
                ++g_counters.miss_stamp;
            else if (!watchers_hold(pc))
                ++g_counters.miss_watch;
            else
                ++g_counters.miss_context;
        }

        // A cache of the item's own that no longer holds: let go of it, and
        // paint (P1 above). Recorded again only once it holds still.
        if (pc.valid && own_cache_ == &pc)
        {
            PaintCacheOps::drop(*this);
            if (paint_watch_)
                PaintCacheOps::note_watch(*this);
            paint(c);
            return;
        }

        const uint32_t stamp = paint_stamp_;   // a mark made while it paints: made again next frame
        WatchList      watch;
        recording().push_back(&watch);
        g_counters.bytes -= pc.rec.bytes();
        // A system trace sees each recording made, nested as they nest, by
        // the item's size (an Item has no type name of its own).
        const bool traced = trace::enabled();
        if (traced)
        {
            char what[48];
            snprintf(what, sizeof what, "record %.0fx%.0f", (double)frame.w, (double)frame.h);
            trace::begin(what);
        }
        const unsigned long long made = g_counters.recorded;
        const RecordMark mark = dl.record_begin();
        if (paint_watch_)
            PaintCacheOps::note_watch(*this);
        paint(c);
        // Not made this frame when a recording under it was: its copy would
        // be of those vertices again, and every level around a subtree that
        // was recorded copied the whole of it once more -- 8 nested
        // full-screen containers around a 30,000-vertex grid made 30-40 ms
        // frames on a phone's small cores (the "record WxH" trace slices).
        // Left as drawn, it is made the next time it is drawn and holds,
        // replaying what is under it: one level a frame. Nor when it is too
        // big to be worth a copy -- left as drawn, not copied and painted again.
        const bool nested = g_counters.recorded != made;
        const bool big    = dl.vertex_count() - mark.vtx > kMaxRecordingVerts;
        const bool ok     = !nested && !big && dl.record_end(mark, origin, pc.rec);
        if (nested || big)
            dl.record_drop(mark);
        recording().pop_back();
        if (traced)
        {
            trace::counter("recorded vertices", (long long)pc.rec.vtx.size());
            trace::end();
        }
        if (nested && !big)
        {
            pc.valid = false;
            pc.rec   = DrawRecording{};
            PaintCacheOps::note_watch_list(watch);
            return;
        }
        if (!ok)
        {
            // Something only a pass of its own can carry (a layer), or too
            // much to be worth a copy: painted the ordinary way from now on.
            refuse(pc);
            pc.valid    = false;
            pc.rec      = DrawRecording{};
            PaintCacheOps::note_watch_list(watch);
            if (!big)
                paint(c);
            return;
        }
        g_counters.bytes += pc.rec.bytes();
        pc.refusals = 0;
        pc.valid    = true;
        pc.stamp    = stamp;
        pc.epoch    = g_epoch;
        pc.font_gen = font::generation();
        pc.atlas    = font::atlas_epoch();
        pc.gfx      = graphics_generation();
        pc.scale    = c.scale;
        pc.px       = c.px;
        pc.opacity  = dl.opacity();
        pc.w        = frame.w;
        pc.h        = frame.h;
        pc.mirrored = mirrored();
        pc.fx       = fx;
        pc.fy       = fy;
        pc.watch.swap(watch);
        if (pc.watch.size() > g_counters.watch_max)
            g_counters.watch_max = pc.watch.size();
        pc.bounds   = extent(pc.rec);
        PaintCacheOps::note_watch_list(pc.watch);
        ++g_counters.recorded;
        dl.replay(pc.rec, origin);
        return;
    }

    static std::vector<float> key;   // the render thread's, reused every frame
    key.clear();
    key.push_back((float)g_epoch);
    key.push_back((float)font::generation());
    // A wiped atlas page: the recording's glyph coordinates name other glyphs.
    key.push_back((float)font::atlas_epoch());
    key.push_back((float)graphics_generation());
    key.push_back(c.scale);
    key.push_back(c.px);
    key.push_back(dl.opacity());
    key.push_back(frame.w);
    key.push_back(frame.h);
    key.push_back(mirrored() ? 1.0f : 0.0f);
    geometry_key(*this, corner, key);

    if (pc.valid && key == pc.key)
    {
        dl.replay(pc.rec, origin);
        ++g_counters.replayed;
        return;
    }

    g_counters.bytes -= pc.rec.bytes();
    // Kept before it paints: `key` is one vector for every cache, and a cache
    // under this one (a container's own, kept from before the switch went
    // off) fills it with its own key as it is painted. Kept after, this cache
    // held the key of the last one under it, never matched, and was recorded
    // again every frame.
    pc.key = key;
    const RecordMark mark = dl.record_begin();
    paint(c);
    if (!dl.record_end(mark, origin, pc.rec))
    {
        // It drew something only a pass of its own can carry. Never again:
        // painted the ordinary way from now on.
        refuse(pc);
        pc.valid    = false;
        g_counters.bytes += pc.rec.bytes();
        paint(c);
        return;
    }
    g_counters.bytes += pc.rec.bytes();
    pc.refusals = 0;
    pc.valid = true;
    ++g_counters.recorded;
    dl.replay(pc.rec, origin);
}

//-----------------------------------------------------------------------------
// Fast frames
//-----------------------------------------------------------------------------
//
// See "Fast frames" in dil.h. A full frame begins by marking every item a
// running fast animation moves (a "target"), and everything holding one,
// which then paints without recordings: a recording would keep the target's
// vertices of one frame and replay them in a later one, where nothing could
// rewrite them. As render() draws a target, it notes the vertices it wrote,
// the transform it drew them under and its opacity -- a "block". A fast frame
// then steps the animations through their fast writers, which say which
// targets moved, and rewrites each one's block from the copy kept: moved by
// how its transform moved (what it is now, against what it was drawn with),
// its colours scaled by how its opacity did. The rest of the list, and so of
// the screen, is last frame's.

namespace {

struct FastBlock
{
    Item*   item     = nullptr;
    uint8_t fields   = 0;       // what the animations moving it change: 1 rotation, 2 opacity, 4 scale
    bool    drawn    = false;   // render() reached it last frame
    bool    ok       = false;   // ...and what it drew can be rewritten in place
    bool    poisoned = false;   // another target was drawn inside it, or it inside one
    bool    outside  = false;   // ...wholly outside its clip, however it turns or fades
    size_t  v0 = 0, v1 = 0;
    ClipRect clip;              // the clip it was drawn under
    Mat2D   parent;             // the transform in force around it, its own aside
    Mat2D   inv_drawn;          // the inverse of parent * its own, as it was drawn
    float   opacity = 1.0f;     // its own, as it was drawn
    std::vector<DrawVert> verts;   // what it drew, as it drew it

    // A translate block: its recording, where it was replayed, the origin it
    // was drawn at and is at now, its x and y then (px), and its extent.
    bool                 translate = false;
    DrawRecording        rec;
    DrawList::ReplaySpan span;
    Vec2                 origin, at;
    float                px0 = 0.0f, py0 = 0.0f;
    ClipRect             ext;
};

struct FastState
{
    std::vector<Animation*>         anims;     // every fast animation alive
    const FastAnimOps*              ops = nullptr;   // how to step them (dil_animation.cpp)
    std::vector<FastBlock>          blocks;    // one per target of the last full frame
    std::unordered_set<const Item*> holders;   // what holds a target: never a recording
    std::vector<FastBlock*>         open;      // targets being drawn, innermost last
    std::vector<Item*>              touched;   // what this fast frame's writers moved
    ClipRect                        damage;    // what it changed on the screen
    uint64_t                        serial  = 0;   // the draw list's, as the last full frame ended
    uint32_t                        tex_clock = 0; // texture_clock() then, or when last found unmoved
    bool                            ready   = false;
    bool                            in      = false;
    // Between begin_fullscreen() and its end(): the screen's own frame, whose
    // list fast frames rewrite. A host's other windows (a popup menu in an OS
    // window of its own) draw in frames of their own after it, into a list
    // of their own.
    bool                            noting  = false;
#ifdef DIL_SOFT
    // Never, with the software renderer: a fast frame rewrites the vertices of
    // what moved, and its draw list holds items, not vertices (dil_draw.h).
    bool                            enabled = false;
#else
    bool                            enabled = true;
#endif
    FastCounters                    counters;
};

FastState& fast_state()
{
    static FastState s;
    return s;
}

FastBlock* fast_block(const Item* it)
{
    for (FastBlock& b : fast_state().blocks)
        if (b.item == it)
            return &b;
    return nullptr;
}

bool fast_refuse()
{
    ++fast_state().counters.refused;
    return false;
}

// A premultiplied colour faded by `k`: all four bytes scale together.
uint32_t fast_fade(uint32_t col, float k)
{
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8)
    {
        const float v = (float)((col >> shift) & 0xFFu) * k + 0.5f;
        out |= (v >= 255.0f ? 255u : (uint32_t)v) << shift;
    }
    return out;
}

} // namespace

struct FastOps
{
    static void mark(Item& it, bool on) { it.fast_target_ = on; }
};

void fast_register(Animation* a, const FastAnimOps* ops)
{
    fast_state().anims.push_back(a);
    fast_state().ops = ops;
}

void fast_unregister(Animation* a)
{
    std::vector<Animation*>& v = fast_state().anims;
    v.erase(std::remove(v.begin(), v.end(), a), v.end());
}

bool in_fast_frame() { return fast_state().in; }

void fast_touch(Item* it)
{
    std::vector<Item*>& t = fast_state().touched;
    if (std::find(t.begin(), t.end(), it) == t.end())
        t.push_back(it);
}

void fast_forget(Item* it)
{
    std::vector<FastBlock>& v = fast_state().blocks;
    v.erase(std::remove_if(v.begin(), v.end(), [it](const FastBlock& b) { return b.item == it; }), v.end());
    fast_state().holders.erase(it);
    fast_state().ready = false;   // a block may have moved in the vector
}

void set_fast_frames(bool on)
{
#ifdef DIL_SOFT
    on = false;   // see FastState::enabled
#endif
    fast_state().enabled = on;
    fast_state().ready   = false;
}
bool fast_frames_enabled() { return fast_state().enabled; }

FastCounters fast_counters() { return fast_state().counters; }

// The top of a full frame (begin_fullscreen): the targets, as the animations
// running now name them. One started during this frame's build is not among
// them, and the next fast frame refuses for it: the full frame after marks it.
static void fast_frame_begin()
{
    FastState& s = fast_state();
    s.ready = false;
    // What fast frames moved was never marked for repaint: marked now, so no
    // recording made once its animation stops holds an older drawing of it.
    for (FastBlock& b : s.blocks)
        if (b.item)
        {
            FastOps::mark(*b.item, false);
            repaint(b.item);
        }
    s.blocks.clear();
    s.holders.clear();
    s.open.clear();
    if (!s.enabled)
        return;
    s.noting = true;
    for (Animation* a : s.anims)
    {
        if (!a->running())
            continue;
        a->refresh_fast_items();   // a native one names what it moves now
        for (Item* it : a->fast_items())
        {
            FastBlock* b = fast_block(it);
            if (!b)
            {
                s.blocks.emplace_back();
                b       = &s.blocks.back();
                b->item = it;
                FastOps::mark(*it, true);
                for (const Item* p = it->parent; p; p = p->parent)
                    s.holders.insert(p);
            }
            b->fields |= a->fast_fields();
        }
    }
}

// The end of a full frame (end()): the list the blocks were noted in.
static void fast_frame_end()
{
    FastState& s = fast_state();
    s.serial    = draw_list().serial();
    s.tex_clock = texture_clock();
    s.ready     = s.enabled;
    s.noting    = false;
}

// Whether a texture the kept list samples was rewritten since `clock`: a
// popup's or a Window's frame, drawn between this list and its fast frame,
// can wipe a font atlas page or give a gradient's ramp row to another
// gradient -- the font atlas spares only pages its own frame drew from, and
// the ramp atlas the last two lists' rows -- and the list would then draw
// that page's or row's new pixels.
static bool fast_textures_moved(const DrawList& dl, uint32_t clock)
{
    auto newer = [clock](TextureId t) { return t && (int32_t)(texture_version(t) - clock) > 0; };
    for (const DrawCmd& c : dl.commands())
        if (newer(c.tex))
            return true;
    for (const CustomEffect& ce : dl.customs())
        for (TextureId t : ce.tex)
            if (newer(t))
                return true;
    return false;
}

static bool fast_holds(const Item* it)
{
    const std::unordered_set<const Item*>& h = fast_state().holders;
    return !h.empty() && h.count(it) != 0;
}

// render() reached a target at opacity 0: nothing drawn, so nothing to
// rewrite -- and the next fast frame refuses, in case it fades in.
static void fast_note_hidden(const Item& it)
{
    if (FastBlock* b = fast_block(&it))
    {
        b->drawn = true;
        b->ok    = false;
    }
}

// render() is about to draw a target: where its drawing starts, and under
// what. `layered`: it draws through a layer of its own, which turns and fades
// the layer's picture rather than its vertices -- not rewritable.
static FastMark fast_block_begin(const Item& it, const DrawList& dl, bool layered)
{
    FastMark   m;
    FastState& s = fast_state();
    FastBlock* b = fast_block(&it);
    if (!b)
        return m;
    b->drawn   = true;
    b->ok      = false;
    b->outside = false;
    // Drawn in another window's frame -- a spinner in a popup that is an OS
    // window of its own: not in the list a fast frame rewrites, so fast
    // frames refuse, and full frames keep it moving.
    if (!s.noting || layered || !recording().empty())
        return m;
    // Moving items inside each other: the inner one's copy would hold the
    // outer one's old transform. Both refuse.
    if (!s.open.empty())
    {
        for (FastBlock* o : s.open)
            o->poisoned = true;
        b->poisoned = true;
    }
    b->parent    = dl.transform();
    b->clip      = dl.clip();
    b->v0        = dl.vertex_count();
    b->translate = false;
    // Translated: only that, with nothing turning or scaling it -- a
    // recording only ever moves. Anything else with it is not done here.
    if (b->fields & 8)
    {
        if (b->fields != 8 || !dl.transform_translation_only() || it.transformed())
            return m;
        m.translate = true;
    }
    m.b       = b;
    m.cmds    = dl.commands().size();
    m.passes  = dl.passes().size();
    m.clip    = dl.clip();
    // Faded by a fast animation: its copy is taken at its own opacity 1.
    m.full_alpha = (b->fields & 2) != 0;
    s.open.push_back(b);
    return m;
}

static void fast_block_end(const Item& it, DrawList& dl, const FastMark& m)
{
    if (!m.b)
        return;
    FastState& s = fast_state();
    if (!s.open.empty())
        s.open.pop_back();
    FastBlock& b = *m.b;
    b.v1 = dl.vertex_count();

    // Drawn at its own opacity 1 (render()): the copy keeps that, and the
    // list gets its opacity now -- what push_opacity() would have given it,
    // to a level.
    std::vector<DrawVert> full;
    if (m.full_alpha)
    {
        DrawVert* const out = dl.vertex_data();
        full.assign(out + b.v0, out + b.v1);
        if (it.opacity < 1.0f)
            for (size_t i = b.v0; i < b.v1; ++i)
                out[i].col = fast_fade(out[i].col, it.opacity);
    }

    if (b.poisoned)
        return;
    // A layer opened inside it: drawn in a pass of its own, as if untransformed.
    if (dl.passes().size() != m.passes)
        return;
    // A clip pushed inside it was turned with it: a rewrite would leave it.
    const std::vector<DrawCmd>& cmds = dl.commands();
    for (size_t i = m.cmds; i < cmds.size(); ++i)
    {
        const ClipRect& c = cmds[i].clip;
        if (c.x0 != m.clip.x0 || c.y0 != m.clip.y0 || c.x1 != m.clip.x1 || c.y1 != m.clip.y1 || cmds[i].pass != 0)
            return;
    }
    if (!invert(b.parent * it.local_transform(), b.inv_drawn))
        return;   // scaled to nothing: no way back from a point
    if (m.full_alpha)
    {
        b.opacity = 1.0f;   // what the copy was drawn at
        b.verts.swap(full);
    }
    else
    {
        b.opacity = it.opacity;
        b.verts.assign(dl.vertices().begin() + (std::ptrdiff_t)b.v0, dl.vertices().begin() + (std::ptrdiff_t)b.v1);
    }
    b.ok = true;

    // Turned about its transformOrigin, it stays inside the circle about that
    // point through its farthest vertex -- under a parent that turns and
    // scales evenly, and with no `transform:` of its own moving the point.
    // Wholly outside the clip it was drawn under (a toolbar on a page out of
    // view), no turn and no fade brings it in: nothing it does is seen.
    // Never for a scale, which can grow it.
    const Mat2D& p = b.parent;
    if (!(b.fields & 4) && !it.transform && fabsf(p.a - p.d) < 1e-4f && fabsf(p.b + p.c) < 1e-4f)
    {
        const Vec2 o  = p.map(it.origin_point());
        float      r2 = 0.0f;
        for (const DrawVert& v : b.verts)
        {
            const float dx = v.pos.x - o.x, dy = v.pos.y - o.y;
            r2 = dx * dx + dy * dy > r2 ? dx * dx + dy * dy : r2;
        }
        const float r = sqrtf(r2);
        const Rect  d = display();
        const float x0 = m.clip.x0 > d.x ? m.clip.x0 : d.x;
        const float y0 = m.clip.y0 > d.y ? m.clip.y0 : d.y;
        const float x1 = m.clip.x1 < d.x + d.w ? m.clip.x1 : d.x + d.w;
        const float y1 = m.clip.y1 < d.y + d.h ? m.clip.y1 : d.y + d.h;
        b.outside = o.x + r <= x0 || o.x - r >= x1 || o.y + r <= y0 || o.y - r >= y1;
    }
}

// Further down, beside want_fast_frame(): takes back this frame's ask.
void unwant_fast_frame();

ClipRect fast_frame_damage() { return fast_state().damage; }

// A translate block's drawing goes into a recording. While it is made, what
// is under it is "inside a recording" (recording()): a paint cache there is
// not culled, and a target inside it is not a block of its own.
static WatchList g_translate_watch;

static void fast_translate_begin(DrawList& dl, FastMark& m, Vec2 origin)
{
    m.origin   = origin;
    m.rec_mark = dl.record_begin();
    g_translate_watch.clear();
    recording().push_back(&g_translate_watch);
}

static bool fast_translate_end(const Item& it, DrawList& dl, const FastMark& m)
{
    FastState& s = fast_state();
    recording().pop_back();
    if (!s.open.empty())
        s.open.pop_back();
    FastBlock& b = *m.b;
    if (!dl.record_end(m.rec_mark, m.origin, b.rec))
        return false;   // the list is as it was; the caller paints it
    PaintCacheOps::note_watch_list(g_translate_watch);
    b.span      = dl.replay_fixed(b.rec, m.origin);
    b.v1        = dl.vertex_count();
    b.origin    = m.origin;
    b.at        = m.origin;
    b.px0       = it.x;
    b.py0       = it.y;
    b.ext       = extent(b.rec);
    b.translate = true;
    b.ok        = !b.poisoned;
    return true;
}

bool fast_frame(float dt)
{
    FastState& s = fast_state();
    s.damage     = ClipRect{};
    if (!s.enabled || !s.ready || !s.ops || draw_list().serial() != s.serial)
        return fast_refuse();
    if (texture_clock() != s.tex_clock)
    {
        if (fast_textures_moved(draw_list(), s.tex_clock))
            return fast_refuse();
        s.tex_clock = texture_clock();   // only others moved: no need to look again
    }
    const float ms  = dt * 1000.0f;
    bool        any = false;
    for (Animation* a : s.anims)
    {
        if (!a->running())
            continue;
        if (!s.ops->steppable(a, ms))
            return fast_refuse();
        if (a->paused())
            continue;
        if (a->fast_native() && a->fast_items().empty())
            return fast_refuse();   // nothing it can move this way now
        any = true;
        for (const Item* it : a->fast_items())
        {
            const FastBlock* b = fast_block(it);
            if (!b || (b->drawn && !b->ok))
                return fast_refuse();
        }
    }
    if (!any)
        return fast_refuse();

    s.in = true;
    s.touched.clear();
    for (Animation* a : s.anims)
        if (a->running() && !a->paused())
        {
            s.ops->tick(a, dt);
            a->fast_apply();   // a native one moves what it names
        }
    s.in = false;

    DrawVert* const out  = draw_list().vertex_data();
    bool            seen = false;
    for (const Item* it : s.touched)
    {
        FastBlock* b = fast_block(it);
        // Not drawn last frame -- what holds it did not draw it -- so nothing
        // on the screen moves.
        if (!b || !b->drawn || !b->ok || b->outside)
            continue;
        seen = true;
        if (b->translate)
        {
            // Moved by how far its x and y have, to whole pixels (no glyph
            // lands between two), its recording placed there in the list.
            const Vec2 to(b->origin.x + roundf(it->x - b->px0), b->origin.y + roundf(it->y - b->py0));
            if (to.x == b->at.x && to.y == b->at.y)
                continue;
            ClipRect r{ fminf(b->at.x, to.x) + b->ext.x0 - 1.0f, fminf(b->at.y, to.y) + b->ext.y0 - 1.0f,
                        fmaxf(b->at.x, to.x) + b->ext.x1 + 1.0f, fmaxf(b->at.y, to.y) + b->ext.y1 + 1.0f };
            draw_list().move_replayed(b->rec, b->span, to);
            b->at = to;
            const Rect d = display();
            r.x0 = fmaxf(r.x0, fmaxf(b->clip.x0, d.x));
            r.y0 = fmaxf(r.y0, fmaxf(b->clip.y0, d.y));
            r.x1 = fminf(r.x1, fminf(b->clip.x1, d.x + d.w));
            r.y1 = fminf(r.y1, fminf(b->clip.y1, d.y + d.h));
            if (!r.empty())
            {
                if (s.damage.empty())
                    s.damage = r;
                else
                {
                    s.damage.x0 = fminf(s.damage.x0, r.x0);
                    s.damage.y0 = fminf(s.damage.y0, r.y0);
                    s.damage.x1 = fmaxf(s.damage.x1, r.x1);
                    s.damage.y1 = fmaxf(s.damage.y1, r.y1);
                }
            }
            continue;
        }
        const Mat2D now  = b->parent * it->local_transform();
        const Mat2D move = now * b->inv_drawn;
        // Grown past what it was drawn at: its curves were cut into as few
        // segments, and its fringe made as thin, as that size needed, and
        // scaled up they show as corners and smears -- a ripple drawn when it
        // was a dot, grown to the button. Left as it is, and the next frame
        // is a full one, which draws it again at its size. Smaller is fine.
        if (move.length_scale() > 1.15f)
        {
            s.ready = false;
            continue;
        }
        const float k    = b->opacity > 0.0f ? it->opacity / b->opacity : 1.0f;
        const bool  turn = !move.identity();
        const bool  fade = k != 1.0f;
        // The damage: where it was drawn and where it is drawn now, a pixel
        // over for the fringe, inside its clip and the display.
        ClipRect was{ 1e30f, 1e30f, -1e30f, -1e30f }, now_at = was;
        auto grow = [](ClipRect& r, Vec2 p) {
            r.x0 = p.x < r.x0 ? p.x : r.x0;
            r.y0 = p.y < r.y0 ? p.y : r.y0;
            r.x1 = p.x > r.x1 ? p.x : r.x1;
            r.y1 = p.y > r.y1 ? p.y : r.y1;
        };
        for (size_t i = 0; i < b->verts.size(); ++i)
        {
            DrawVert v = b->verts[i];
            if (turn)
                v.pos = move.map(v.pos);
            if (fade)
                v.col = fast_fade(v.col, k);
            grow(was, out[b->v0 + i].pos);
            grow(now_at, v.pos);
            out[b->v0 + i] = v;
        }
        if (b->verts.empty())
            continue;
        const Rect d = display();
        ClipRect   r{ fminf(was.x0, now_at.x0) - 1.0f, fminf(was.y0, now_at.y0) - 1.0f,
                      fmaxf(was.x1, now_at.x1) + 1.0f, fmaxf(was.y1, now_at.y1) + 1.0f };
        r.x0 = fmaxf(r.x0, fmaxf(b->clip.x0, d.x));
        r.y0 = fmaxf(r.y0, fmaxf(b->clip.y0, d.y));
        r.x1 = fminf(r.x1, fminf(b->clip.x1, d.x + d.w));
        r.y1 = fminf(r.y1, fminf(b->clip.y1, d.y + d.h));
        if (r.empty())
            continue;
        if (s.damage.empty())
            s.damage = r;
        else
        {
            s.damage.x0 = fminf(s.damage.x0, r.x0);
            s.damage.y0 = fminf(s.damage.y0, r.y0);
            s.damage.x1 = fmaxf(s.damage.x1, r.x1);
            s.damage.y1 = fmaxf(s.damage.y1, r.y1);
        }
    }
    ++s.counters.drawn;

    // Nothing they move is on the screen -- a spinner on a page out of view:
    // no frames for them at all, until something else draws one (and finds
    // them drawn again) or one is due to end, which its component says. A
    // frame each vsync to show nothing was a core's worth of work on the
    // phone (an app's roaster screen, 2026-10-20).
    if (!seen)
    {
        unwant_fast_frame();
        float soonest = -1.0f;
        for (const Animation* a : s.anims)
            if (a->running() && !a->paused())
            {
                const float rest = s.ops->rest_ms(a);
                if (rest >= 0.0f && (soonest < 0.0f || rest < soonest))
                    soonest = rest;
            }
        if (soonest >= 0.0f)
            want_frame_in((double)soonest / 1000.0);
        ++s.counters.unseen;
    }
    return true;
}

void Item::hit_at(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    // Nothing is painted at all below a certain opacity, so nothing there can
    // be pressed either -- the rule for a fully transparent item.
    if (opacity <= 0.0f)
        return;

    if (transformed())
    {
        // Through the projective map's inverse when it turns out of the
        // plane.
        if (projective())
        {
            if (!g_perspective->unproject(*this, p))
                return;
        }
        else
        {
            Mat2D inv;
            if (!invert(local_transform(), inv))
                return;   // flattened to nothing: there is no "on it" left
            p = inv.map(p);
        }
    }
    hit(c, p, out);
}

//-----------------------------------------------------------------------------
// z order
//-----------------------------------------------------------------------------
//
// Level by level rather than sorted: sibling lists are short, nearly every
// level holds everything at z 0, and this allocates nothing. A list with no z
// in it at all takes the plain loop.

void Panel::paint_panel_and(const Ctx& c, const std::vector<Item*>& kids, void (*swap)(void*), void* swap_ctx)
{
    const bool below = any_below(kids);
    if (below)
    {
        if (clips())
            c.dl->push_clip(frame.tl(), frame.br());
        if (swap)
            swap(swap_ctx);
        paint_children(c, kids, ZPass::Below);
        if (swap)
            swap(swap_ctx);
        if (clips())
            c.dl->pop_clip();
    }
    // Outside the clip: the background is the box the clip is made of, so
    // clipping it to itself would shave its own border.
    paint_panel(c);
    if (kids.empty())
        return;
    if (clips())
        c.dl->push_clip(frame.tl(), frame.br());
    if (swap)
        swap(swap_ctx);
    paint_children(c, kids, below ? ZPass::Above : ZPass::All);
    if (swap)
        swap(swap_ctx);
    if (clips())
        c.dl->pop_clip();
}

void Panel::paint_kids(const Ctx& c, const std::vector<Item*>& kids, ZPass pass)
{
    if (kids.empty())
        return;
    if (clips())
        c.dl->push_clip(frame.tl(), frame.br());
    paint_children(c, kids, pass);
    if (clips())
        c.dl->pop_clip();
}

void Panel::hit_self_and(const Ctx& c, const std::vector<Item*>& kids, Vec2 p,
                         std::vector<PointerHandler*>& out, void (*swap)(void*), void* swap_ctx)
{
    // What a clipped container hides takes nothing either.
    const bool in    = !clips() || frame.contains(p);
    const bool below = in && any_below(kids);
    if (in)
    {
        if (swap)
            swap(swap_ctx);
        hit_children(c, kids, p, out, below ? ZPass::Above : ZPass::All);
        if (swap)
            swap(swap_ctx);
    }
    hit_self(p, out);
    if (below)
    {
        if (swap)
            swap(swap_ctx);
        hit_children(c, kids, p, out, ZPass::Below);
        if (swap)
            swap(swap_ctx);
    }
}

namespace {

float z_of(const Item* it)
{
    const float z = it->z;
    return z == z ? z : 0.0f;   // NaN: as if unwritten
}

bool layered(const std::vector<Item*>& kids)
{
    for (const Item* it : kids)
        if (it->z != 0.0f)
            return true;
    return false;
}

bool in_pass(const Item* it, ZPass pass)
{
    return pass == ZPass::All || ((z_of(it) < 0.0f) == (pass == ZPass::Below));
}

// `kids` in paint order: lowest z first, equal z in the order they were added
// -- one stable sort, where a pass per distinct z was quadratic in the
// children (review 2026-11-02f). Kids already in order, as a screen that
// writes rising z's has them, are handed back as they are, with no copy.
const std::vector<Item*>& paint_order(const std::vector<Item*>& kids, std::vector<Item*>& sorted)
{
    bool in_order = true;
    for (size_t i = 1; i < kids.size() && in_order; ++i)
        in_order = z_of(kids[i - 1]) <= z_of(kids[i]);
    if (in_order)
        return kids;
    sorted = kids;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const Item* a, const Item* b) { return z_of(a) < z_of(b); });
    return sorted;
}

} // namespace

bool any_below(const std::vector<Item*>& kids)
{
    for (const Item* it : kids)
        if (z_of(it) < 0.0f)
            return true;
    return false;
}

void paint_children(const Ctx& c, const std::vector<Item*>& kids, ZPass pass)
{
    if (!layered(kids))
    {
        if (pass == ZPass::Below)
            return;
        for (Item* it : kids)
            if (it->laid_out())
                it->render(c);
        return;
    }
    std::vector<Item*> sorted;
    for (Item* it : paint_order(kids, sorted))
        if (it->laid_out() && in_pass(it, pass))
            it->render(c);
}

void hit_children(const Ctx& c, const std::vector<Item*>& kids, Vec2 p,
                  std::vector<PointerHandler*>& out, ZPass pass)
{
    if (!layered(kids))
    {
        if (pass == ZPass::Below)
            return;
        for (size_t i = kids.size(); i-- > 0;)
            kids[i]->hit_at(c, p, out);
        return;
    }
    std::vector<Item*> sorted;
    const std::vector<Item*>& order = paint_order(kids, sorted);
    for (size_t i = order.size(); i-- > 0;)
        if (in_pass(order[i], pass))
            order[i]->hit_at(c, p, out);
}

//-----------------------------------------------------------------------------
// Text
//-----------------------------------------------------------------------------

float Text::font_px() const
{
    return font::text_px(pixel_size, app_font);
}

font::Style Text::style(float px_scale) const
{
    return style_at(px_scale, font_size_mode != 0 && fit_.out > 0.0f ? fit_.out : font_px());
}

font::Style Text::style_at(float px_scale, float px) const
{
    const int weight = font_bold ? font::WeightBold : font_weight;
    // The app font, when this text names no family of its own; the answer
    // moves with font::generation(), which set_app_font() bumps.
    if (!sel_valid_ || sel_gen_ != font::generation() || sel_weight_ != weight || sel_italic_ != font_italic ||
        sel_family_ != font_family)
    {
        sel_        = font::select(font::text_family(font_family, app_font), weight, font_italic);
        sel_family_ = font_family;
        sel_weight_ = weight;
        sel_italic_ = font_italic;
        sel_gen_    = font::generation();
        sel_valid_  = true;
    }
    const font::Selected& sel = sel_;
    font::Style s;
    s.face        = sel.face;
    s.fake_bold   = sel.fake_bold;
    s.fake_italic = sel.fake_italic;
    s.px          = px;
    s.letter_spacing = letter_spacing;
    s.word_spacing   = word_spacing;
    s.small_caps     = capitalization == Capitalization::SmallCaps;
    // Complex text (TEXT bidi, dil/cmake/dil_text.cmake): a paragraph with no strong
    // character reads the way the layout does, and the shaper is told the language.
    s.rtl_default = mirrored();
    s.lang        = i18n::current_language();
    s.hyphenate   = hyphenation;
    s.hyph_lang   = hyphenation_language.c_str();
    s.sdf         = distance_field;

    // lineHeight: a multiple of what the font advances a line by, or an
    // absolute number when the mode says so -- and that one is in dp, like
    // every other length written in a screen.
    s.line_height = line_height_fixed ? line_height * px_scale
                                      : line_height * font::line_height(s.face, s.px);
    if (s.line_height <= 0.0f)
        s.line_height = font::line_height(s.face, s.px);
    return s;
}

// `text` in the case capitalization asks for, made again only when either
// changed.
const std::string& Text::cased() const
{
    if (!cased_)
        cased_.reset(new Cased());   // its mode is MixedCase, which this is not: a miss
    Cased& c = *cased_;
    if (c.mode != capitalization || c.from != text)
    {
        c.from = text;
        c.mode = capitalization;
        c.to   = capitalization == Capitalization::AllUppercase ? ucase::upper(text)
               : capitalization == Capitalization::AllLowercase ? ucase::lower(text)
               : capitalization == Capitalization::SmallCaps    ? text   // drawn so, not recased
                                                                : ucase::capitalize(text);
    }
    return c.to;
}

void Text::set_rich(const std::string& plain, const RichSpan* spans, int count)
{
    plain_ = plain;
    rich_spans_.assign(spans, spans + (count > 0 ? count : 0));
    rich_ = true;
    ++rich_gen_;
    links_.clear();   // the new runs' links come after
}

// Layout `slot`, made again only when what it would be made from changed.
const font::Layout& Text::laid(int slot, const font::Style& s, const std::string& body_, float wrap_w,
                               font::Wrap w, font::Elide e) const
{
    Laid& l = slot_(slot);
    last_ = slot;
    const int weight = (font_bold ? 1 : 0) | (font_italic ? 2 : 0) | (int)((unsigned)font_weight << 2);
    if (l.valid && l.wrap_w == wrap_w && l.wrap == w && l.elide == e && l.max_lines == maximum_line_count &&
        l.weight == weight && l.rich_gen == rich_gen_ && l.link_col == link_color.u32() &&
        l.st.face == s.face && l.st.px == s.px &&
        l.st.fake_bold == s.fake_bold && l.st.fake_italic == s.fake_italic &&
        l.st.line_height == s.line_height && l.st.dir == s.dir && l.st.rtl_default == s.rtl_default &&
        l.st.hyphenate == s.hyphenate && l.hyph_lang == hyphenation_language &&
        l.st.letter_spacing == s.letter_spacing && l.st.word_spacing == s.word_spacing &&
        l.st.small_caps == s.small_caps &&
        l.lang_ver == i18n::version() && l.body == body_)
        return l.lay;
    build_spans(s);
    font::lay_out(l.lay, s, body_.c_str(), body_.c_str() + body_.size(), fspans_.data(), (int)fspans_.size(),
                  wrap_w, w, maximum_line_count, e);
    static uint32_t revs = 0;
    l.rev       = ++revs;
    l.body      = body_;
    l.st        = s;
    l.wrap_w    = wrap_w;
    l.wrap      = w;
    l.elide     = e;
    l.max_lines = maximum_line_count;
    l.weight    = weight;
    l.rich_gen  = rich_gen_;
    l.link_col  = link_color.u32();
    l.lang_ver  = i18n::version();
    l.hyph_lang = hyphenation_language;
    l.valid     = true;
    return l.lay;
}

// The runs in the form the font system wants: a face per run, picked the same
// way the Text's own is, so <b> inside a serif Text is serif bold.
void Text::build_spans(const font::Style& base) const
{
    fspans_.clear();
    if (rich_spans_.empty())
        return;
    fspans_.reserve(rich_spans_.size());

    for (const RichSpan& r : rich_spans_)
    {
        font::Span s;
        s.from = r.from;
        s.to   = r.to;
        if (r.px > 0.0f)
            s.px = r.px;
        else if (r.scale > 0.0f)
            s.px = base.px * r.scale;   // <font size="+2">: relative to the Text's own
        // <u> and a link underlined, <s> and <del> struck out: StyledText.
        s.deco = (uint8_t)((r.underline > 0 || r.link >= 0 ? font::kUnderline : 0) |
                           (r.strike > 0 ? font::kStrikeOut : 0));
        if (r.has_color)
        {
            s.col     = r.color;
            s.has_col = true;
        }
        else if (r.link >= 0)
        {
            s.col     = link_color.u32();
            s.has_col = true;
        }
        if (r.bold >= 0 || r.italic >= 0)
        {
            const int  w  = r.bold > 0 ? font::WeightBold
                                       : (font_bold ? font::WeightBold : font_weight);
            const bool it = r.italic > 0 ? true : font_italic;
            const font::Selected sel =
                font::select(font::text_family(font_family, app_font), w, it);
            s.face        = sel.face;
            s.has_style   = true;
            s.fake_bold   = sel.fake_bold;
            s.fake_italic = sel.fake_italic;
        }
        else
        {
            s.has_style   = true;
            s.fake_bold   = base.fake_bold;
            s.fake_italic = base.fake_italic;
        }
        fspans_.push_back(s);
    }
}

// fontSizeMode (a search): the largest whole dp size between
// the minimum and the text's own at which it fits the box -- the minimum when
// none does -- worked out again only when what it depends on changed.
float Text::fit_px(const Ctx& c, const std::string& body_, float box, float box_h, font::Wrap w) const
{
    const float k      = c.scale > 0.0f ? c.scale : 1.0f;
    const float own    = font_px();
    const float min_px = fminf(own, minimum_pixel_size >= 0.0f ? minimum_pixel_size : 12.0f * k);
    Fit& f = fit_;
    const font::Style at_own = style_at(c.scale, own);
    if (f.body == body_ && f.box == box && f.box_h == box_h && f.px == own && f.min_px == min_px &&
        f.scale == k && f.mode == font_size_mode && f.max_lines == maximum_line_count && f.wrap == (int)w &&
        f.elide == (int)elide && f.out > 0.0f && f.st.face == at_own.face && f.st.fake_bold == at_own.fake_bold &&
        f.st.fake_italic == at_own.fake_italic && f.st.letter_spacing == at_own.letter_spacing &&
        f.st.word_spacing == at_own.word_spacing && f.st.small_caps == at_own.small_caps &&
        f.st.line_height == at_own.line_height && f.st.hyphenate == at_own.hyphenate &&
        f.st.rtl_default == at_own.rtl_default && f.rich_gen == rich_gen_ && f.font_gen == font::generation() &&
        f.lang_ver == i18n::version())
        return f.out;
    const bool  across = font_size_mode == 1 || font_size_mode == 3;
    const bool  down   = font_size_mode == 2 || font_size_mode == 3;
    const float wrap_w = (w != font::Wrap::None || elide != font::Elide::None) ? box : 0.0f;
    auto fits = [&](float px) {
        const font::Style s = style_at(c.scale, px);
        build_spans(s);
        font::Layout lay;
        font::lay_out(lay, s, body_.c_str(), body_.c_str() + body_.size(), fspans_.data(), (int)fspans_.size(),
                      wrap_w, w, maximum_line_count, elide);
        return (!across || lay.w <= box + 0.5f) && (!down || lay.h <= box_h + 0.5f) && !lay.truncated;
    };
    float out = own;
    if (!fits(own))
    {
        // Whole dp, the largest that fits.
        int lo = (int)ceilf(min_px / k), hi = (int)floorf(own / k);
        if (hi * k >= own)
            --hi;
        int best = lo;
        while (lo <= hi)
        {
            const int mid = (lo + hi) / 2;
            if (fits((float)mid * k))
            {
                best = mid;
                lo   = mid + 1;
            }
            else
                hi = mid - 1;
        }
        out = fmaxf(min_px, (float)best * k);
    }
    f.body      = body_;
    f.box       = box;
    f.box_h     = box_h;
    f.px        = own;
    f.min_px    = min_px;
    f.scale     = k;
    f.mode      = font_size_mode;
    f.max_lines = maximum_line_count;
    f.wrap      = (int)w;
    f.elide     = (int)elide;
    f.out       = out;
    f.st        = at_own;
    f.rich_gen  = rich_gen_;
    f.font_gen  = font::generation();
    f.lang_ver  = i18n::version();
    return out;
}

// The font's ascent at the size this text is drawn at: where its first line
// sits, from the top of the item.
float Text::baseline() const
{
    const font::Style s = style();
    // Lower by however far a bigger span on the first line moved its baseline
    // down (font::Line::base).
    float down = 0.0f;
    const Laid& l = slot_(last_);
    if (l.valid && !l.lay.lines.empty() && l.lay.lines[0].h > 0.0f && l.st.face == s.face && l.st.px == s.px)
        down = l.lay.lines[0].base - floorf(font::ascent(s.face, s.px) + 0.5f);
    return pad_top() + font::ascent(s.face, s.px) + down;
}

Size Text::measure_content(const Ctx& c, Constraints con)
{
    refresh_markup();
    // Its own size, fitted or not: what it is drawn at changes nothing here.
    const font::Style s = style_at(c.scale, font_px());

    const std::string& body_ = body();

    const float pad_w = pad_left() + pad_right();
    const float pad_h = pad_top() + pad_bottom();

    // An empty string still occupies a line box, so a label appearing or
    // disappearing does not make the rest of the column jump.
    if (body_.empty())
    {
        Laid& l = laid_[0];
        l.lay.lines.clear();
        l.lay.w = 0.0f;
        l.lay.h = s.line_height;
        l.lay.truncated = false;
        l.valid = false;
        last_   = 0;
        return { pad_w, s.line_height + pad_h };
    }

    const font::Wrap w = effective_wrap();
    const float wrap_w = (w != font::Wrap::None && bounded(con.max_w))
                             ? fmaxf(1.0f, con.max_w - pad_w) : 0.0f;

    // Measured unelided: eliding is what happens when the text meets the width
    // it was given, and that is not known until it has one. DIL reports the
    // same -- an elided Text still asks for the room the whole string wants.
    // A wrapping text asked with no width to wrap at has a slot of its own
    // (laid_wide_, dil.h), so that ask and the one at a width do not take
    // turns in one.
    const int slot = (w != font::Wrap::None && wrap_w == 0.0f) ? 2 : 0;
    const font::Layout& lay = laid(slot, s, body_, wrap_w, w, font::Elide::None);
    return { lay.w + pad_w, lay.h + pad_h };
}

Size Text::implicit_size(const Ctx& c)
{
    Size s = measure_content(c, Constraints{});
    if (frame.w > 0.0f && effective_wrap() != font::Wrap::None)
    {
        Constraints at;
        at.max_w = frame.w;
        s.h      = measure_content(c, at).h;
    }
    // The width is the text's whole width, held to `minWidth` but not cut to
    // `maxWidth`: the maximum is where the text elides, and what reads a
    // Text's implicitWidth wants to know how wide it would be uncut -- an
    // IconLabel asks it so that its Button can ask for room. Cut, a Button
    // laid out narrow once asked for no more than it had and never grew.
    const Size b = implicit_bounded(s);
    return Size{ implicit_w >= 0.0f ? b.w : (s.w < min_w ? min_w : s.w), b.h };
}

void Text::paint(const Ctx& c)
{
    refresh_markup();   // a Text whose size is set is painted without being measured
    // Tappable from the first frame it has something to say a tap to.
    if (on_link_activated && !link_tap_)
    {
        link_tap_.reset(new TextLinkTap(*this));
        link_tap_->attach(*this);
    }
    if (clip && c.dl && visible)
    {
        c.dl->push_clip(frame.tl(), frame.br());
        paint_text(c);
        c.dl->pop_clip();
        return;
    }
    paint_text(c);
}

void Text::paint_text(const Ctx& c)
{
    const std::string& body_ = body();
    if (!visible || body_.empty())
        return;

    const font::Wrap  w = effective_wrap();

    // The width the text meets: what wraps it, what elides it, and what it is
    // aligned inside -- the box less its padding.
    const float left  = frame.x + pad_left();
    const float box   = fmaxf(0.0f, frame.w - pad_left() - pad_right());
    const float box_h = fmaxf(0.0f, frame.h - pad_top() - pad_bottom());
    const float wrap_w = (w != font::Wrap::None || elide != font::Elide::None) ? box : 0.0f;

    // fontSizeMode: the size it fits the box at, then drawn at that.
    fit_.out = font_size_mode != 0 ? fit_px(c, body_, box, box_h, w) : 0.0f;
    const font::Style s = style(c.scale);

    const font::Layout& lay = laid(1, s, body_, wrap_w, w, elide);

    // effectiveHorizontalAlignment: a mirrored Text's written left is its right.
    // Left unwritten (Implicit) it follows each paragraph's own direction.
    const int line_align = h_align == Align::Implicit ? font::kAlignAuto
                    : h_align == Align::Justify ? font::kAlignJustify
                    : (mirror_align(h_align) == Align::Center) ? 1
                    : (mirror_align(h_align) == Align::End)    ? 2
                                                               : 0;
    // In a box taller than its lines, verticalAlignment says where they go.
    float top = frame.y + pad_top();
    if (v_align != Align::Start && box_h > lay.h)
        top += (box_h - lay.h) * (v_align == Align::Center ? 0.5f : 1.0f);

    // Where it went, for link_at().
    paint_left_  = left;
    paint_top_   = top;
    paint_box_   = box;
    paint_align_ = line_align;
    paint_scale_ = c.scale > 0.0f ? c.scale : 1.0f;

    // From what it drew last time, when that still holds (P5). Not for a text
    // of many lines, whose recording would hold every line where drawing it
    // draws only those inside the clip.
    if (!c.dl)
    {
        draw_text(c, s, lay, left, top, box, line_align);   // a layout test: nothing to keep
        return;
    }
    DrawList&  dl  = *c.dl;
    const bool can = dl.transform_translation_only() && lay.lines.size() <= 64;
    Vec2       at(0.0f, 0.0f);
    if (can)
    {
        at = Vec2(left + dl.transform().tx, top + dl.transform().ty);
        // Text lands on whole units of its own coordinates (font::draw), so
        // the phase that matters is the fraction of where it is in them.
        // A system rasteriser's glyphs (font::set_raster: DirectWrite's hinted
        // or ClearType ones) are put on whole device pixels instead, so there
        // the phase is where it lands on the screen: kept at one fraction and
        // replayed at another, a hinted stem fell between two pixels (a list
        // scrolled by part of a pixel; review 2026-11-20).
        const bool    dev   = font::raster() != font::Raster::Stb;
        const float   ux    = dev ? at.x : left, uy = dev ? at.y : top;
        const float   fx    = ux - font::snap_down(ux), fy = uy - font::snap_down(uy);
        const uint8_t flags = (uint8_t)((int)text_style | (font_strikeout ? 8 : 0) | (font_underline ? 16 : 0) |
                                        (distance_field ? 32 : 0));
        Quads&        q     = quads_;
        if (q.valid && q.rev == laid_[1].rev && q.col == color.u32() && q.style_col == style_color.u32() &&
            q.epoch == font::atlas_epoch() && q.font_gen == font::generation() && q.fx == fx && q.fy == fy &&
            q.opacity == dl.opacity() && q.box == box && q.px == c.px && q.scale == c.scale && q.align == line_align &&
            q.flags == flags)
        {
            dl.replay(q.rec, at);
            return;
        }
        const RecordMark mark = dl.record_begin();
        draw_text(c, s, lay, left, top, box, line_align);
        q.valid = dl.record_end(mark, at, q.rec);
        if (q.valid)
        {
            q.rev       = laid_[1].rev;
            q.col       = color.u32();
            q.style_col = style_color.u32();
            q.epoch     = font::atlas_epoch();
            q.font_gen  = font::generation();
            q.fx        = fx;
            q.fy        = fy;
            q.opacity   = dl.opacity();
            q.box       = box;
            q.px        = c.px;
            q.scale     = c.scale;
            q.align     = line_align;
            q.flags     = flags;
            dl.replay(q.rec, at);
            return;
        }
    }
    draw_text(c, s, lay, left, top, box, line_align);
}

void Text::draw_text(const Ctx& c, const font::Style& s, const font::Layout& lay, float left, float top,
                     float box, int line_align)
{
    const std::string& body_ = body();

    // What the runs are drawn with -- made here, where they are drawn, not
    // before paint_text() knows whether it only replays what it drew last
    // time: a rich text picked a face for each of its runs on every paint
    // (review 2026-12-11 A12).
    build_spans(s);

    // Text.style: the same layout drawn in styleColor first, every run in it
    // (a run's own colour is the text's, not its outline's).
    if (text_style != TextStyle::Normal && style_color.opaque())
    {
        // The frame thread's, kept so an outlined label allocates nothing.
        static std::vector<font::Span> plain;
        plain.assign(fspans_.begin(), fspans_.end());
        for (font::Span& sp : plain)
            sp.has_col = false;
        const uint32_t sc = style_color.u32();
        auto ghost = [&](float dx, float dy) {
            font::draw(c.dl, s, lay, body_.c_str(), plain.data(), (int)plain.size(),
                       Vec2(left + dx, top + dy), sc, line_align, box);
        };
        // About half a dp, and never under a device pixel: the width of a thin
        // outline comes to on a phone. In whole pixels, as font::draw() starts
        // a run on the pixel at or before where it is asked to: 1.575 one way
        // and the other came out 2 pixels up and left and 1 down and right.
        const float d = fmaxf(1.0f, roundf(fmaxf(c.px, 0.6f * c.scale)));
        if (text_style == TextStyle::Outline)
        {
            const float k = fmaxf(1.0f, roundf(d * 0.7071f));
            ghost(-d, 0.0f); ghost(d, 0.0f); ghost(0.0f, -d); ghost(0.0f, d);
            ghost(-k, -k);   ghost(k, -k);   ghost(-k, k);    ghost(k, k);
        }
        else
            ghost(0.0f, text_style == TextStyle::Raised ? d : -d);
    }

    font::draw(c.dl, s, lay, body_.c_str(), fspans_.data(), (int)fspans_.size(),
               Vec2(left, top), color.u32(), line_align, box);

    // font.strikeout / font.underline: each line's own extent, as aligned.
    if ((font_strikeout || font_underline) && !lay.lines.empty())
    {
        // Placed as on a line of the text's own height, from its baseline: a
        // line a bigger span made taller (Line::base) carries them down with it.
        const float lh    = s.line_height > 0.0f ? s.line_height : font::line_height(s.face, s.px);
        const float a0    = floorf(font::ascent(s.face, s.px) + 0.5f);
        // From the baseline by the face's own metrics (post's underline
        // position and thickness; a strikeout a third of the ascent up)
        // Quick's text node places them. A share of the line height put the
        // underline a pixel lower than the font's own.
        float under = 0.0f, thick = 0.0f;
        font::decoration_metrics(s.face, s.px, s.fake_bold ? 700 : 400, under, thick);
        thick = fmaxf(c.px, thick);
        for (size_t i = 0; i < lay.lines.size(); ++i)
        {
            const font::Line& ln = lay.lines[i];
            if (ln.width <= 0.0f)
                continue;
            // As font::draw() puts the line: implicit alignment by its own
            // direction, so a mirrored or right-to-left line's underline is
            // under it at the right.
            const float text_x = font::line_left(s, lay, body_.c_str(), i, left, line_align, box);
            const float text_y = font::snap_down(top) + (ln.h > 0.0f ? ln.top + ln.base - a0 : font::line_offset(i, lh));

            // A justified line reaches across the box.
            const float wd = font::justify_space(lay, body_.c_str(), i, line_align, box) > 0.0f ? box : ln.width;
            const float base = text_y + a0;
            if (font_strikeout)
            {
                const float ys = roundf(base - font::ascent(s.face, s.px) / 3.0f);
                c.dl->add_rect_filled(Vec2(text_x, ys), Vec2(text_x + wd, ys + thick), color.u32());
            }
            if (font_underline)
            {
                const float yu = roundf(base + under);
                c.dl->add_rect_filled(Vec2(text_x, yu), Vec2(text_x + wd, yu + thick), color.u32());
            }
        }
    }
}

std::string Text::link_at_px(Vec2 p) const
{
    if (paint_scale_ <= 0.0f)
        return {};
    return link_at((p.x - frame.x) / paint_scale_, (p.y - frame.y) / paint_scale_);
}

void TextLinkTap::handle_press(const Ctx& c, EventPoint& p)
{
    if (point_ >= 0 || !t_.on_link_activated)
        return;
    std::string link = t_.link_at_px(t_.to_local(p.pos));   // in the text's own coordinates
    if (link.empty())
        return;   // not on a link: the press is someone else's
    // On a link the press is the text's, which the Text takes there; a
    // list under it can still take it back once it becomes a drag.
    if (!grab_exclusive(c, p))
        return;
    point_ = p.id;
    link_  = std::move(link);
}

void TextLinkTap::handle_release(const Ctx& c, EventPoint& p)
{
    if (p.id != point_)
        return;
    point_ = -1;
    if (p.exclusive == this && p.distance_from_press() <= drag_threshold(c) &&
        t_.link_at_px(t_.to_local(p.pos)) == link_ && t_.on_link_activated)
        t_.on_link_activated(t_.link_activated_ctx, link_);
}

void TextLinkTap::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id == point_)
        point_ = -1;
}

int TextLinkTap::cursor_at(const Ctx&, Vec2 at) const
{
    if (cursor_shape >= 0)
        return cursor_shape;
    if (!t_.on_link_activated || t_.link_at_px(t_.to_local(at)).empty())
        return -1;
    return 13;   // Dil.PointingHandCursor
}

std::string Text::link_at(float at_x, float at_y) const
{
    const Laid& l = laid_[1];   // what paint() drew
    if (links_.empty() || !l.valid || rich_spans_.empty())
        return {};
    const Vec2   p(frame.x + at_x * paint_scale_, frame.y + at_y * paint_scale_);
    build_spans(l.st);   // the runs as that layout had them: a paint that only replays makes none
    const size_t at = font::hit(l.st, l.lay, l.body.c_str(), fspans_.data(), (int)fspans_.size(),
                                Vec2(paint_left_, paint_top_), paint_align_, paint_box_, p);
    if (at == font::kNoHit)
        return {};
    for (const RichSpan& r : rich_spans_)
        if (at >= r.from && at < r.to && r.link >= 0 && (size_t)r.link < links_.size())
            return links_[(size_t)r.link];
    return {};
}

//-----------------------------------------------------------------------------
// BoxLayout
//-----------------------------------------------------------------------------

// A pager's pages at the pager's size (page_len, dil.h): what a page's own
// binding wrote since is written over. The write marked the page, so it is
// measured again here whatever it kept.
void BoxLayout::hold_pages_()
{
    const bool vert = axis == Axis::Vertical;
    for (Item* it : children)
    {
        if (!it || it->no_layout)
            continue;
        SizeMode& along_mode  = vert ? it->h_mode : it->w_mode;
        SizeMode& across_mode = vert ? it->w_mode : it->h_mode;
        float&    along_frac  = vert ? it->h_frac : it->w_frac;
        float&    along_off   = vert ? it->h_off : it->w_off;
        float&    across_frac = vert ? it->w_frac : it->h_frac;
        float&    across_off  = vert ? it->w_off : it->h_off;
        if (along_mode == SizeMode::Affine && along_frac == 0.0f && along_off == page_len &&
            across_mode == SizeMode::Fill && across_frac == 0.0f && across_off == 0.0f)
            continue;
        along_mode  = SizeMode::Affine;
        along_frac  = 0.0f;
        along_off   = page_len;
        across_mode = SizeMode::Fill;
        across_frac = 0.0f;
        across_off  = 0.0f;
    }
}

Size BoxLayout::implicit_size(const Ctx& c)
{
    Size s = measure_content(c, Constraints{});
    // The height at the width it has: a row's wrapping Text (Layout.fillWidth)
    // is as many lines tall as that width makes it.
    if (frame.w > 0.0f)
    {
        Constraints at;
        at.max_w = frame.w;
        s.h      = measure_content(c, at).h;
    }
    return implicit_bounded(s);
}

Size BoxLayout::measure_content(const Ctx& c, Constraints con)
{
    if (order_due)
        apply_order_();
    if (page_len >= 0.0f)
        hold_pages_();
    const bool  vert = axis == Axis::Vertical;
    const float pad_w = pad_left() + pad_right();
    const float pad_h = pad_top() + pad_bottom();
    const float pad_main  = vert ? pad_h : pad_w;
    const float pad_cross = vert ? pad_w : pad_h;

    // The cross axis is narrowed by padding; the main axis is left free, since
    // measuring is about finding out how much the children actually want.
    Constraints child;
    if (vert)
    {
        child.max_w = bounded(con.max_w) ? fmaxf(0.0f, con.max_w - pad_w) : kUnbounded;
        child.max_h = kUnbounded;
    }
    else
    {
        child.max_w = kUnbounded;
        child.max_h = bounded(con.max_h) ? fmaxf(0.0f, con.max_h - pad_h) : kUnbounded;
    }

    float total   = 0.0f;   // along the main axis
    float widest  = 0.0f;   // the largest cross extent
    int   shown   = 0;

    for (Item* it : children)
    {
        if (!placed_(it))
            continue;
        // Layout.* margins are room a child takes, and across the layout they
        // also narrow what it is measured against.
        Constraints mine = child;
        const float mc   = margins_of(it, vert);
        if (vert && bounded(mine.max_w))
            mine.max_w = fmaxf(0.0f, mine.max_w - mc);
        if (!vert && bounded(mine.max_h))
            mine.max_h = fmaxf(0.0f, mine.max_h - mc);
        const Size s = it->measure(c, mine);
        total += preferred(it, !vert, main_of(axis, s)) + margins_of(it, !vert);
        const float cr = preferred(it, vert, cross_of(axis, s)) + mc;
        if (cr > widest)
            widest = cr;
        ++shown;
    }

    if (shown > 1)
        total += spacing * (float)(shown - 1);

    // A row with less room than its children want: those that fill give some
    // back, as arrange() will make them (in proportion to how far each is
    // above its minimum), and each one that does is measured again at the
    // width it will really have. A column of wrapping text or a Flow beside a
    // picture is taller at that width than at the one it asked for, and the
    // row has to be as tall as that, or what follows it is drawn over it.
    if (!vert && bounded(con.max_w) && shown > 0)
    {
        const float slack = (con.max_w - pad_w) - total;
        if (slack < 0.0f)
        {
            float room = 0.0f;
            for (Item* it : children)
                if (placed_(it) && fill_of(it, true) == 1)
                    room += fmaxf(0.0f, preferred(it, true, it->measured().w) - it->min_w);
            if (room > 0.0f)
            {
                const float f = fminf(1.0f, -slack / room);
                widest = 0.0f;
                for (Item* it : children)
                {
                    if (!placed_(it))
                        continue;
                    const float mc = margins_of(it, false);
                    Size s = it->measured();
                    if (fill_of(it, true) == 1)
                    {
                        const float want = preferred(it, true, s.w);
                        const float w    = want - fmaxf(0.0f, want - it->min_w) * f;
                        if (w < s.w - 0.5f)
                        {
                            Constraints mine = child;
                            mine.max_w = fmaxf(0.0f, w);
                            if (bounded(mine.max_h))
                                mine.max_h = fmaxf(0.0f, mine.max_h - mc);
                            s = it->measure(c, mine);
                        }
                    }
                    const float cr = preferred(it, false, s.h) + mc;
                    if (cr > widest)
                        widest = cr;
                }
                total -= fminf(room, -slack);
            }
        }
    }

    total  += pad_main;
    widest += pad_cross;

    return vert ? Size{ widest, total } : Size{ total, widest };
}

// One thing on a line that has room to spare and a stretch factor on it: a
// layout's child, or a grid's column or row. `size` is its preferred size and
// what it comes out as; margins count as part of it.
struct StretchBox
{
    double size   = 0.0;
    double max    = 0.0;
    int    factor = -1;      // none given: < 0
    bool   grows  = false;   // it fills, or may
};

// The room to spare on a line where something gives a factor above 0, shared as
// a CSS flex line shares it: the boxes that have a factor and can grow aim at
// the factors' proportions of what they hold together plus the spare room. One
// that would go below its preferred size or above its maximum is fixed there,
// and the rest is shared again. The others keep their preferred size. False,
// and nothing changed, when no box gives a factor.
static bool share_stretch(std::vector<StretchBox>& boxes, double slack)
{
    bool                     factored = false;
    std::vector<StretchBox*> open;
    double                   room = slack;
    for (StretchBox& b : boxes)
    {
        if (b.factor <= 0)
            continue;
        factored = true;
        if (b.grows && b.max > b.size)
        {
            open.push_back(&b);
            room += b.size;
        }
    }
    if (!factored)
        return false;

    while (!open.empty())
    {
        double factors = 0.0;
        for (const StretchBox* b : open)
            factors += b->factor;

        // By how much the limits push the shares up (> 0) or down (< 0).
        double pushed = 0.0;
        for (const StretchBox* b : open)
        {
            const double aim = room * b->factor / factors;
            pushed += std::min(std::max(aim, b->size), b->max) - aim;
        }

        // Fix the boxes held on the side that pushed more; all of them when
        // the two sides cancel.
        const double          total = room;
        std::vector<StretchBox*> rest;
        for (StretchBox* b : open)
        {
            const double aim  = total * b->factor / factors;
            const double held = std::min(std::max(aim, b->size), b->max);
            const bool   fix  = pushed > 1e-6 ? held > aim : pushed < -1e-6 ? held < aim : true;
            if (fix)
            {
                b->size = held;
                room -= held;
            }
            else
                rest.push_back(b);
        }
        open.swap(rest);
    }
    return true;
}

bool BoxLayout::share_by_stretch(float slack, float& unused)
{
    std::vector<StretchBox> boxes(shares_.size());
    double before = 0.0;
    for (size_t i = 0; i < shares_.size(); ++i)
    {
        const Share& sh = shares_[i];
        StretchBox&  b  = boxes[i];
        b.size   = (double)sh.size + sh.margin;
        b.grows  = sh.weight > 0.0f && (sh.cell || sh.max > sh.size);
        b.max    = sh.cell ? (double)kUnbounded : (double)sh.max + sh.margin;
        b.factor = sh.factor;
        before += b.size;
    }
    if (!share_stretch(boxes, slack))
        return false;
    double after = 0.0;
    for (size_t i = 0; i < shares_.size(); ++i)
    {
        after += boxes[i].size;
        shares_[i].size = (float)(boxes[i].size - shares_[i].margin);
    }
    unused = fmaxf(0.0f, slack - (float)(after - before));
    return true;
}

void BoxLayout::arrange(const Ctx& c, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    frame = final_rect;
    if (order_due)
        apply_order_();
    if (page_len >= 0.0f)
        hold_pages_();

    const Rect  content = Rect{ final_rect.x + pad_left(), final_rect.y + pad_top(),
                                fmaxf(0.0f, final_rect.w - pad_left() - pad_right()),
                                fmaxf(0.0f, final_rect.h - pad_top() - pad_bottom()) };
    // What the row leaves out or floats at this width (an EditableToolBar's).
    if (fit_fn)
    {
        fit_fn(fit_ctx, c, *this, content, 0);
        sort_aside_();
    }
    const bool  vert    = axis == Axis::Vertical;
    const float main_avail  = vert ? content.h : content.w;
    const float cross_avail = vert ? content.w : content.h;

    // layoutDirection, turned over again when the layout is mirrored.
    const bool rtl = right_to_left != mirrored_;

    // Measure again: the cross extent on offer here is the one actually
    // granted, which may differ from what measure_content() guessed.
    shares_.clear();
    float used  = 0.0f;
    int   shown = 0;

    for (Item* it : children)
    {
        if (!placed_(it))
            continue;

        Constraints child;
        const float slot = fmaxf(0.0f, cross_avail - margins_of(it, vert));
        if (vert) { child.max_w = slot;       child.max_h = kUnbounded; }
        else      { child.max_w = kUnbounded; child.max_h = slot; }
        const Size s = it->measure(c, child);

        Share sh;
        sh.size = preferred(it, !vert, main_of(axis, s));
        sh.min  = vert ? it->min_h : it->min_w;
        sh.max  = vert ? it->max_h : it->max_w;

        // Layout.fillWidth: true shares room like a stretch of at least 1, and
        // gives room back when there is too little; false keeps the preferred
        // size whatever `stretch` says; unwritten, `stretch` alone decides.
        const int fill = fill_of(it, !vert);
        sh.weight   = fill == 1 ? fmaxf(it->stretch, 1.0f) : (fill == 0 ? 0.0f : it->stretch);
        sh.shrinks  = fill == 1;
        sh.attached = it->layout != nullptr;
        sh.cell     = it->layout && it->layout->along != Align::Stretch;

        used += sh.size + margins_of(it, !vert);
        shares_.push_back(sh);
        ++shown;
    }

    if (shown > 1)
        used += spacing * (float)(shown - 1);

    float slack  = main_avail - used;
    float unused = 0.0f;   // what nothing took, which Layout.centerIn splits round the children

    // Layout.horizontalStretchFactor / verticalStretchFactor: once a child
    // gives one, room to spare is shared by the factors -- share_stretch().
    bool by_stretch = false;
    if (slack > 0.0f)
    {
        size_t k = 0;
        for (Item* it : children)
        {
            if (!placed_(it))
                continue;
            Share& sh = shares_[k++];
            sh.factor = it->layout ? (vert ? it->layout->stretch_v : it->layout->stretch_h) : -1;
            sh.margin = margins_of(it, !vert);
            by_stretch = by_stretch || sh.factor > 0;
        }
        if (by_stretch)
            by_stretch = share_by_stretch(slack, unused);
    }

    if (slack > 0.0f && !by_stretch)
    {
        // Room to spare goes by weight. A child that reaches its maximum stops
        // there, and what it could not take goes round again to the others if
        // it wrote Layout.*; otherwise it goes unused, as it
        // always did in DIL.
        float remaining = slack;
        unused          = slack;
        for (size_t round = 0; round <= shares_.size() && remaining > 0.001f; ++round)
        {
            float total = 0.0f;
            for (const Share& sh : shares_)
                if (sh.weight > 0.0f && !sh.full)
                    total += sh.weight;
            if (total <= 0.0f)
                break;

            float spent   = 0.0f;
            bool  clamped = false;
            for (Share& sh : shares_)
            {
                if (sh.weight <= 0.0f || sh.full)
                    continue;
                float add = remaining * (sh.weight / total);
                // A cell with Layout.alignment along the line keeps what it is
                // given; the child is placed inside it below.
                if (sh.size + add > sh.max && !sh.cell)
                {
                    const float fits = fmaxf(0.0f, sh.max - sh.size);
                    if (!sh.attached)
                        spent += add - fits;   // not shared again
                    add     = fits;
                    sh.full = true;
                    clamped = true;
                }
                sh.size += add;
                spent   += add;
            }
            remaining -= spent;
            unused = remaining;
            if (!clamped)
                break;
        }
    }
    else if (slack < 0.0f)
    {
        // Too little room: children that fill give some back, each in
        // proportion to how far it is above its minimum. Whatever
        // is still over is clipped, as DIL always has.
        float room = 0.0f;
        for (const Share& sh : shares_)
            if (sh.shrinks)
                room += fmaxf(0.0f, sh.size - sh.min);
        if (room > 0.0f)
        {
            const float f = fminf(1.0f, -slack / room);
            for (Share& sh : shares_)
                if (sh.shrinks)
                    sh.size -= fmaxf(0.0f, sh.size - sh.min) * f;
        }
    }

    float  cursor = vert ? content.y : content.x;
    size_t k      = 0;

    // A child centred in the layout (Layout.centerIn: `anchors.centerIn:
    // parent` on a child of a layout) puts the children in the middle of the
    // room they leave rather than at its start.
    if (unused > 0.0f)
        for (Item* it : children)
            if (placed_(it) && it->layout && it->layout->center)
            {
                cursor += unused * 0.5f;
                break;
            }

    for (Item* it : children)
    {
        if (!placed_(it))
            continue;

        const Share& sh = shares_[k++];
        Size         s  = it->measured();

        float main_sz = vert ? fit(sh.size, it->min_h, it->max_h) : fit(sh.size, it->min_w, it->max_w);
        // Its cell along the line: wider than the child only for a share that
        // kept room past its maximum (Layout.alignment along the line).
        const float cell = sh.cell ? fmaxf(sh.size, main_sz) : main_sz;

        // Across: the whole slot inside the margins when it fills -- by
        // Layout.fillWidth when written, by `alignment: stretch` otherwise --
        // and its preferred size placed by its alignment when not.
        const float slot  = fmaxf(0.0f, cross_avail - margins_of(it, vert));

        // A row that gave a child less width than it asked for -- a wrapping
        // Text with Layout.fillWidth -- measures it again at that width, so
        // its height is that of the lines it now has.
        if (!vert && main_sz < s.w - 0.5f)
        {
            Constraints again;
            again.max_w = main_sz;
            again.max_h = slot;
            s           = it->measure(c, again);
        }
        const int   fill  = fill_of(it, vert);
        const bool  fills = fill >= 0 ? fill == 1 : it->align == Align::Stretch;

        float cross_sz = fills ? slot : preferred(it, vert, cross_of(axis, s));
        cross_sz = vert ? fit(cross_sz, it->min_w, fminf(it->max_w, slot))
                        : fit(cross_sz, it->min_h, fminf(it->max_h, slot));

        float cross_pos = (vert ? content.x : content.y) + margin_before(it, vert);
        if (it->align == Align::Center)   cross_pos += (slot - cross_sz) * 0.5f;
        else if (it->align == Align::End) cross_pos += slot - cross_sz;

        cursor += margin_before(it, !vert);
        float main_pos = cursor;
        if (cell > main_sz)
        {
            const Align al = it->layout->along;
            if (al == Align::Center)   main_pos += (cell - main_sz) * 0.5f;
            else if (al == Align::End) main_pos += cell - main_sz;
        }
        Rect r = vert ? Rect{ cross_pos, main_pos,  cross_sz, main_sz }
                      : Rect{ main_pos,  cross_pos, main_sz,  cross_sz };

        // Right to left is the same layout turned over about the content's
        // centre: a row runs from its right edge, and in a column what was at
        // the start of the width is at its end.
        if (rtl)
            r.x = 2.0f * content.x + content.w - r.x - r.w;

        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, r);

        cursor += cell + (margins_of(it, !vert) - margin_before(it, !vert)) + spacing;
    }

    // What it floated, placed now that the rest is.
    if (fit_fn)
        fit_fn(fit_ctx, c, *this, content, 1);
}

void BoxLayout::paint(const Ctx& c)
{
    if (!visible)
        return;

    paint_panel_and(c, aside.empty() ? children : shown_kids_());
}

// By item, for aside_of()'s binary search.
void BoxLayout::sort_aside_()
{
    std::sort(aside.begin(), aside.end(),
              [](const Aside& a, const Aside& b) { return (uintptr_t)a.item < (uintptr_t)b.item; });
}

// The children but those taken out of the row (aside, not drawn): what paint
// and hit go through while an EditableToolBar has pieces in ⋯.
const std::vector<Item*>& BoxLayout::shown_kids_()
{
    shown_.clear();
    for (Item* it : children)
        if (shows(it))
            shown_.push_back(it);
    return shown_;
}

void BoxLayout::tick(const Ctx& c)
{
    // By index: a handler a tick runs -- a Timer's, a Request's -- may create
    // into this container, which moves its children (review 2026-11-02f).
    for (size_t i = 0; i < children.size(); ++i)
        if (Item* const it = children[i]; it->visible)
            it->tick(c);
}

void BoxLayout::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!laid_out() || !enabled)
        return;

    // Top down: the last child painted is the one on top.
    hit_self_and(c, aside.empty() ? children : shown_kids_(), p, out);
}

//-----------------------------------------------------------------------------
// GridLayout
//-----------------------------------------------------------------------------

float GridLayout::extent(const std::vector<Track>& t, int first, int span, float gap)
{
    float sum = 0.0f;
    int   n   = 0;
    for (int i = first; i < first + span && i < (int)t.size(); ++i, ++n)
        sum += t[(size_t)i].size;
    return n > 1 ? sum + gap * (float)(n - 1) : sum;
}

// Places children row-major, sizes the columns, then the rows. Runs from
// measure_content and again from arrange, because the width actually granted
// may differ from the width that was guessed.
void GridLayout::solve(const Ctx& c, float avail_w)
{
    // No more columns, rows or rows spanned than a grid has any use for: each
    // column is an entry in the arrays below and each row a line of
    // `occupied`, so `columns: 2147483647` written for "one row" (or a
    // Layout.row worked out wrong) ran out of memory or never came back
    // (review 2026-11-14).
    const int   kMostTracks = 16384;
    const int   ncols = columns > 0 ? (columns < kMostTracks ? columns : kMostTracks) : 1;
    const float gap_x = spacing;
    const float gap_y = row_spacing >= 0.0f ? row_spacing : spacing;

    // ---- placement ---------------------------------------------------------
    //
    // `occupied` is row-major, ncols per row, and grows as rows are reached. It
    // is what lets a rowSpan from above push later children along.
    std::vector<uint8_t> occupied;
    auto taken = [&](int r, int ci) {
        const size_t i = (size_t)r * (size_t)ncols + (size_t)ci;
        return i < occupied.size() && occupied[i] != 0;
    };
    auto occupy = [&](int r, int ci) {
        const size_t i = (size_t)r * (size_t)ncols + (size_t)ci;
        if (i >= occupied.size())
            occupied.resize(i + 1, 0);
        occupied[i] = 1;
    };

    // col -1 marks a child that takes no part, and is skipped everywhere below.
    cells_.assign(children.size(), Cell{});

    int nrows = 1;
    auto place = [&](size_t i, int r, int ci) {
        Cell& cell = cells_[i];
        cell.col = ci;
        cell.row = r;
        for (int dr = 0; dr < cell.span_r; ++dr)
            for (int k = 0; k < cell.span_c; ++k)
                occupy(r + dr, ci + k);
        if (r + cell.span_r > nrows)
            nrows = r + cell.span_r;
    };

    // Spans, clamped once here so measure and arrange cannot disagree. Then
    // the children in order, in GridLayout's placement order
    // them: one given Layout.row or Layout.column takes that cell (the other
    // of the two is 0) and moves the flow there, so the children after it go
    // on from it; the rest take the next cell, row-major, whose whole span --
    // every column and every row of it -- is still free. Placing the given
    // cells first and flowing the rest from the top put a child after a
    // positioned one back at the start, and a rowSpan only looked at its first
    // row, so it could cover a given cell below it (review 2026-11-04,
    // by running it).
    int row = 0, col = 0;   // the flow's cursor
    for (size_t i = 0; i < children.size(); ++i)
    {
        Item* const it = children[i];
        if (!it->laid_out())
            continue;

        const LayoutAttached* L = it->layout;
        Cell& cell  = cells_[i];
        cell.span_c = it->column_span < 1 ? 1 : (it->column_span > ncols ? ncols : it->column_span);
        cell.span_r = it->row_span    < 1 ? 1 : (it->row_span > kMostTracks ? kMostTracks : it->row_span);

        if (L && (L->row >= 0 || L->column >= 0))
        {
            row          = L->row > 0 ? (L->row < kMostTracks ? L->row : kMostTracks) : 0;
            const int ci = L->column > 0 ? L->column : 0;
            // A column past the grid is not taken (it is ignored and the
            // child from the given row instead).
            if (ci < ncols)
            {
                col = ci + cell.span_c > ncols ? ncols - cell.span_c : ci;
                place(i, row, col);
                continue;
            }
        }

        // The next cell whose span is free, wrapping to a new row as needed.
        // Terminates: a row past everything placed is always free.
        for (;;)
        {
            bool free = col + cell.span_c <= ncols;
            for (int dr = 0; dr < cell.span_r && free; ++dr)
                for (int k = 0; k < cell.span_c && free; ++k)
                    free = !taken(row + dr, col + k);
            if (free)
                break;
            if (++col >= ncols)
            {
                col = 0;
                ++row;
            }
        }
        place(i, row, col);
    }

    // ---- columns -----------------------------------------------------------
    //
    // Start from content width, a spanning child split evenly across its
    // columns. Too wide: scale every column down together. Room to spare: give
    // it to columns holding a child that stretches, or share it evenly when
    // none do -- a grid on a phone is expected to span its width, not huddle at
    // the left, and a Rectangle has no content width at all. An unbounded width
    // (a grid inside a HorizontalLayout, say) keeps the content widths as-is.
    std::vector<float> width((size_t)ncols, 0.0f);
    std::vector<float> share((size_t)ncols, 0.0f);
    // Layout.horizontalStretchFactor: a column's is the largest of its
    // children's; the most a column grows to is the
    // largest of its growing children's maxima.
    std::vector<int>   factor((size_t)ncols, -1);
    std::vector<float> most((size_t)ncols, 0.0f);

    const Constraints free_box{};
    for (size_t i = 0; i < children.size(); ++i)
    {
        const Cell& cell = cells_[i];
        if (cell.col < 0)
            continue;

        Item* const it  = children[i];
        const Size  s   = it->measure(c, free_box);
        const float per = (preferred(it, true, s.w) + margins_of(it, true)) / (float)cell.span_c;

        // Layout.fillWidth: true asks for room like a stretch of 1; false for none.
        const int   fill   = fill_of(it, true);
        const float weight = fill == 1 ? fmaxf(it->stretch, 1.0f) : (fill == 0 ? 0.0f : it->stretch);
        const int   f      = it->layout ? it->layout->stretch_h : -1;
        const float top    = weight > 0.0f ? (it->max_w + margins_of(it, true)) / (float)cell.span_c : per;
        for (int k = 0; k < cell.span_c; ++k)
        {
            const size_t ci = (size_t)(cell.col + k);
            width[ci]  = fmaxf(width[ci], per);
            share[ci]  = fmaxf(share[ci], weight);
            factor[ci] = std::max(factor[ci], f);
            most[ci]   = fmaxf(most[ci], top);
        }
    }

    if (bounded(avail_w))
    {
        const float usable = fmaxf(0.0f, avail_w - padding * 2.0f - gap_x * (float)(ncols - 1));

        float natural = 0.0f, share_total = 0.0f;
        for (int i = 0; i < ncols; ++i)
        {
            natural     += width[(size_t)i];
            share_total += share[(size_t)i];
        }

        if (natural > usable)
        {
            const float k = natural > 0.0f ? usable / natural : 0.0f;
            for (float& v : width)
                v *= k;
        }
        else
        {
            const float slack = usable - natural;
            std::vector<StretchBox> boxes((size_t)ncols);
            for (size_t i = 0; i < (size_t)ncols; ++i)
            {
                boxes[i].size   = width[i];
                boxes[i].grows  = share[i] > 0.0f;
                boxes[i].max    = fmax((double)most[i], (double)width[i]);
                boxes[i].factor = factor[i];
            }
            if (share_stretch(boxes, slack))
                for (size_t i = 0; i < (size_t)ncols; ++i)
                    width[i] = (float)boxes[i].size;
            else
                for (int i = 0; i < ncols; ++i)
                    width[(size_t)i] += share_total > 0.0f
                                      ? slack * (share[(size_t)i] / share_total)
                                      : slack / (float)ncols;
        }
    }

    // uniformCellSizes: every column as wide as the room shared out evenly, or as
    // the widest when the width is not bounded.
    if (uniform)
    {
        float each = 0.0f;
        if (bounded(avail_w))
            each = fmaxf(0.0f, avail_w - padding * 2.0f - gap_x * (float)(ncols - 1)) / (float)ncols;
        else
            for (float v : width)
                each = fmaxf(each, v);
        for (float& v : width)
            v = each;
    }

    cols_.assign((size_t)ncols, Track{});
    float at_x = padding;
    for (int i = 0; i < ncols; ++i)
    {
        cols_[(size_t)i].pos  = at_x;
        cols_[(size_t)i].size = width[(size_t)i];
        at_x += width[(size_t)i] + gap_x;
    }
    content_w_ = at_x - gap_x + padding;

    // ---- rows, now that every cell's width is known ------------------------
    rows_.assign((size_t)nrows, Track{});
    for (size_t i = 0; i < children.size(); ++i)
    {
        const Cell& cell = cells_[i];
        if (cell.col < 0)
            continue;

        Constraints box;
        box.max_w = fmaxf(0.0f, extent(cols_, cell.col, cell.span_c, gap_x) - margins_of(children[i], true));
        box.max_h = kUnbounded;

        const Size  s   = children[i]->measure(c, box);
        const float per = (preferred(children[i], false, s.h) + margins_of(children[i], false)) /
                          (float)cell.span_r;
        for (int r = 0; r < cell.span_r; ++r)
        {
            Track& t = rows_[(size_t)(cell.row + r)];
            t.size = fmaxf(t.size, per);
        }
    }

    if (uniform)
    {
        float tallest = 0.0f;
        for (const Track& t : rows_)
            tallest = fmaxf(tallest, t.size);
        for (Track& t : rows_)
            t.size = tallest;
    }

    float at_y = padding;
    for (Track& t : rows_)
    {
        t.pos = at_y;
        at_y += t.size + gap_y;
    }
    content_h_ = at_y - gap_y + padding;
}

Size GridLayout::measure_content(const Ctx& c, Constraints con)
{
    solve(c, con.max_w);
    return { content_w_, content_h_ };
}

void GridLayout::arrange(const Ctx& c, Rect final_rect)
{
    DIL_COUNT_ARRANGE();
    frame = final_rect;
    solve(c, final_rect.w);

    // Right to left, the first column is the rightmost: the grid turned over.
    const bool rtl = right_to_left != mirrored_;

    const float gap_x = spacing;
    const float gap_y = row_spacing >= 0.0f ? row_spacing : spacing;

    // Height to spare goes to the rows holding a child that fills its height,
    // as GridLayout gives it. A grid with none keeps its rows as they are.
    const float spare = final_rect.h - content_h_;
    if (spare > 0.0f)
    {
        std::vector<uint8_t> grows(rows_.size(), 0);
        std::vector<int>     factor(rows_.size(), -1);
        std::vector<float>   most(rows_.size(), 0.0f);
        int n = 0;
        for (size_t i = 0; i < children.size() && i < cells_.size(); ++i)
        {
            const Cell& cell = cells_[i];
            if (cell.col < 0 || fill_of(children[i], false) != 1)
                continue;
            Item* const it  = children[i];
            const int   f   = it->layout ? it->layout->stretch_v : -1;
            const float top = (it->max_h + margins_of(it, false)) / (float)cell.span_r;
            for (int r = 0; r < cell.span_r; ++r)
            {
                const size_t ri = (size_t)(cell.row + r);
                factor[ri] = std::max(factor[ri], f);
                most[ri]   = fmaxf(most[ri], top);
                if (!grows[ri])
                {
                    grows[ri] = 1;
                    ++n;
                }
            }
        }
        // Layout.verticalStretchFactor: shared by the factors (see
        // share_stretch()); without one, evenly among the rows that grow.
        std::vector<StretchBox> boxes(rows_.size());
        for (size_t r = 0; r < rows_.size(); ++r)
        {
            boxes[r].size   = rows_[r].size;
            boxes[r].grows  = grows[r] != 0;
            boxes[r].max    = fmax((double)most[r], (double)rows_[r].size);
            boxes[r].factor = factor[r];
        }
        if (n > 0 && share_stretch(boxes, spare))
        {
            float shift = 0.0f;
            for (size_t r = 0; r < rows_.size(); ++r)
            {
                rows_[r].pos += shift;
                const float grew = (float)boxes[r].size - rows_[r].size;
                rows_[r].size += grew;
                shift += grew;
            }
        }
        else if (n > 0)
        {
            const float per   = spare / (float)n;
            float       shift = 0.0f;
            for (size_t r = 0; r < rows_.size(); ++r)
            {
                rows_[r].pos += shift;
                if (grows[r])
                {
                    rows_[r].size += per;
                    shift += per;
                }
            }
        }
    }

    for (size_t i = 0; i < children.size() && i < cells_.size(); ++i)
    {
        const Cell& cell = cells_[i];
        if (cell.col < 0)
            continue;

        Item* const it = children[i];

        // The cell inside the child's Layout.* margins.
        const float w  = fmaxf(0.0f, extent(cols_, cell.col, cell.span_c, gap_x) - margins_of(it, true));
        const float h  = fmaxf(0.0f, extent(rows_, cell.row, cell.span_r, gap_y) - margins_of(it, false));
        const float cx = final_rect.x + cols_[(size_t)cell.col].pos + margin_before(it, true);
        const float cy = final_rect.y + rows_[(size_t)cell.row].pos + margin_before(it, false);

        // measured() is from solve()'s row pass, taken at this cell's width. A
        // child fills its cell's width by `alignment: stretch` and its height
        // unless Layout.alignment gave a vertical flag -- in both cases unless
        // it wrote Layout.fillWidth or fillHeight, which decide.
        const Size  s      = it->measured();
        const int   fill_w = fill_of(it, true);
        const int   fill_h = fill_of(it, false);
        const bool  wide   = fill_w >= 0 ? fill_w == 1 : it->align == Align::Stretch;
        const bool  tall   = fill_h >= 0 ? fill_h == 1
                                         : !(it->layout && it->layout->v_align != Align::Stretch);
        const float iw     = wide ? w : fminf(preferred(it, true, s.w), w);
        const float ih     = tall ? h : fminf(preferred(it, false, s.h), h);

        float ix = cx;
        if (it->align == Align::Center)   ix += (w - iw) * 0.5f;
        else if (it->align == Align::End) ix += w - iw;

        float iy = cy;
        const Align va = it->layout ? it->layout->v_align : Align::Stretch;
        if (va == Align::Center)   iy += (h - ih) * 0.5f;
        else if (va == Align::End) iy += h - ih;

        if (rtl)
            ix = 2.0f * final_rect.x + final_rect.w - ix - iw;
        it->resolve_mirror(pass_mirror_, pass_inherit_);
        it->arrange_to(c, Rect{ ix, iy, iw, ih });
    }
}

void GridLayout::paint(const Ctx& c)
{
    if (!visible)
        return;

    paint_panel_and(c, children);
}

void GridLayout::tick(const Ctx& c)
{
    // By index: a handler a tick runs -- a Timer's, a Request's -- may create
    // into this container, which moves its children (review 2026-11-02f).
    for (size_t i = 0; i < children.size(); ++i)
        if (Item* const it = children[i]; it->visible)
            it->tick(c);
}

void GridLayout::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!laid_out() || !enabled)
        return;

    // Top down: the last child painted is the one on top.
    hit_self_and(c, children, p, out);
}

//-----------------------------------------------------------------------------
// Positioners: what Row, Column, Flow and Grid share
//-----------------------------------------------------------------------------
//
// Arranging is in each one's own file; painting, ticking and taps are the same
// for all four, and small enough to live here.

Rect Positioner::inner(Rect r) const
{
    const float l = pad_left(), t = pad_top();
    return { r.x + l, r.y + t,
             fmaxf(0.0f, r.w - l - pad_right()), fmaxf(0.0f, r.h - t - pad_bottom()) };
}

float Positioner::align_in(Align a, float start, float extent, float size)
{
    if (a == Align::Center) return start + (extent - size) * 0.5f;
    if (a == Align::End)    return start + extent - size;
    return start;
}

void Positioner::paint(const Ctx& c)
{
    if (!visible)
        return;
    if (hook)
        paint_panel_and(c, children, [](void* h) { static_cast<PositionerHook*>(h)->swap(); }, hook);
    else
        paint_panel_and(c, children);
}

void Positioner::tick(const Ctx& c)
{
    // By index: a handler a tick runs -- a Timer's, a Request's -- may create
    // into this container, which moves its children (review 2026-11-02f).
    for (size_t i = 0; i < children.size(); ++i)
        if (Item* const it = children[i]; it->visible)
            it->tick(c);
}

void Positioner::hit(const Ctx& c, Vec2 p, std::vector<PointerHandler*>& out)
{
    if (!laid_out() || !enabled)
        return;

    // Top down: the last child painted is the one on top.
    if (hook)
        hit_self_and(c, children, p, out, [](void* h) { static_cast<PositionerHook*>(h)->swap(); }, hook);
    else
        hit_self_and(c, children, p, out);
}

//-----------------------------------------------------------------------------
// Frame helpers
//-----------------------------------------------------------------------------

namespace {

struct FrameState
{
    DrawList dl;
    Rect     display{};
    float    dt   = 0.0f;
    double   time = 0.0;
};

FrameState& fstate()
{
    static FrameState f;
    return f;
}

} // namespace

namespace {
void (*g_drag_item_gone)(Item*) = nullptr;
} // namespace
void set_drag_item_gone_hook(void (*hook)(Item* it)) { g_drag_item_gone = hook; }
namespace {
void (*g_grab_item_gone)(Item*) = nullptr;
} // namespace
void set_grab_item_gone_hook(void (*hook)(Item* it)) { g_grab_item_gone = hook; }
void grab_item_gone(Item* it)
{
    if (g_grab_item_gone)
        g_grab_item_gone(it);
}
void drag_item_gone(Item* it)
{
    if (g_drag_item_gone)
        g_drag_item_gone(it);
}

void set_display(Rect r)                   { fstate().display = r; }
Rect display()                             { return fstate().display; }
namespace {
uint64_t g_frame_serial = 0;
void (*g_timer_sweep)(const Ctx&) = nullptr;
} // namespace

namespace {
double g_frame_origin  = 0.0;
bool   g_frame_started = false;

// Frames on screen (dil.h).
uint64_t g_build_serial       = 0;       // begin_fullscreen()s so far
uint64_t g_shown_build        = 0;       // the newest build on screen
bool     g_host_notes_shown   = false;   // the host calls note_frame_shown()
double   g_frame_began_ms     = 0.0;     // this frame's set_frame_time(), phase clock
double   g_last_frame_ms      = 0.0;
void (*g_shown_hooks[kMaxFrameTaskHooks])() = {};
int      g_shown_hook_count   = 0;

// `took_ms` < 0: not known (a host that does not say when it presents).
void shown_now(double took_ms)
{
    g_shown_build   = g_build_serial;
    g_last_frame_ms = took_ms > 0.0 ? took_ms : 0.0;
    for (int i = 0; i < g_shown_hook_count; ++i)
        g_shown_hooks[i]();
}
} // namespace

uint64_t build_serial() { return g_build_serial; }
uint64_t shown_build_serial() { return g_shown_build; }
double   last_frame_ms() { return g_last_frame_ms; }

void host_notes_frames_shown() { g_host_notes_shown = true; }

void note_frame_shown()
{
    host_notes_frames_shown();
    shown_now(g_frame_began_ms > 0.0 ? phase_clock_ms() - g_frame_began_ms : -1.0);
}

void add_frame_shown_hook(void (*run)())
{
    if (!run)
        return;
    for (int i = 0; i < g_shown_hook_count; ++i)
        if (g_shown_hooks[i] == run)
            return;
    if (g_shown_hook_count < kMaxFrameTaskHooks)
    {
        g_shown_hooks[g_shown_hook_count++] = run;
        return;
    }
    ::dil::log_error("dil", "add_frame_shown_hook: more than %d hooks; this one is not installed",
                     kMaxFrameTaskHooks);
}

void set_frame_time(float dt, double time)
{
    // A host that does not say when it presents: by the start of this frame the
    // last one's build was put on screen (dil.h). Said once per build.
    if (!g_host_notes_shown && g_shown_build != g_build_serial)
        shown_now(-1.0);
    g_frame_began_ms = phase_clock_ms();
    fstate().dt   = dt;
    fstate().time = time;
    // A clock that reads less than where it started has started over.
    if (!g_frame_started || time < g_frame_origin)
    {
        g_frame_origin  = time;
        g_frame_started = true;
    }
    ++g_frame_serial;
}
double   frame_time() { return fstate().time; }
double   frame_origin() { return g_frame_origin; }
void     reset_frame_origin() { g_frame_started = false; }
uint64_t frame_serial() { return g_frame_serial; }

namespace {
bool (*g_timer_restless)() = nullptr;
}
void set_timer_sweep(void (*sweep)(const Ctx&), bool (*restless)())
{
    g_timer_sweep    = sweep;
    g_timer_restless = restless;
}
namespace {
struct Unreached
{
    Item* it;
    void (*fn)(Item&, const Ctx&);
};
std::vector<Unreached>& unreached()
{
    static std::vector<Unreached> v;
    return v;
}
} // namespace

void tick_if_unreached(Item* it, void (*fn)(Item&, const Ctx&))
{
    if (!it || !fn)
        return;
    for (const Unreached& u : unreached())
        if (u.it == it && u.fn == fn)
            return;
    unreached().push_back(Unreached{ it, fn });
    want_next_frame();
}

void forget_unreached(const Item* it)
{
    // Not erased: the sweep may be walking the list (a handler it ran may
    // destroy an element), so the entry is only emptied.
    for (Unreached& u : unreached())
        if (u.it == it)
            u.it = nullptr;
}

void tick_unreached_timers(const Ctx& c)
{
    if (g_timer_sweep)
        g_timer_sweep(c);
    std::vector<Unreached>& v = unreached();
    if (v.empty())
        return;
    // By index: what a handler asks for meanwhile is delivered in this sweep.
    for (size_t i = 0; i < v.size(); ++i)
    {
        const Unreached u = v[i];
        v[i].it = nullptr;
        if (u.it)
            u.fn(*u.it, c);
    }
    v.clear();
}

namespace {
FrameWants g_wants;
bool       g_wants_fast = false;
}

namespace {
void (*g_want_probe)(void*) = nullptr;
void (*g_window_layout)(const Ctx&) = nullptr;
bool     g_in_window_layout = false;
uint64_t g_windows_laid_at  = 0;   // layout_mark_clock() as the windows were last laid out
}
void set_window_layout_hook(void (*fn)(const Ctx& c)) { g_window_layout = fn; }
namespace {
void (*g_unhosted_layout)(const Ctx&) = nullptr;
}
void set_unhosted_windows_layout(void (*fn)(const Ctx& c)) { g_unhosted_layout = fn; }
void lay_out_windows(const Ctx& c)
{
    // Not from inside itself: a window's tree is no screen's build.
    if (g_in_window_layout)
        return;
    g_in_window_layout = true;
    if (g_window_layout)
        g_window_layout(c);
    // ...and those no host lays out: hidden, or not drawn yet (dil_window.h).
    if (g_unhosted_layout)
        g_unhosted_layout(c);
    g_in_window_layout = false;
    g_windows_laid_at  = layout_mark_clock();
}
void lay_out_windows_again(const Ctx& c)
{
    if (layout_mark_clock() == g_windows_laid_at)
        return;
    lay_out_windows(c);
}
void set_want_probe(void (*probe)(void*)) { g_want_probe = probe; }

void want_next_frame()
{
    g_wants.next = true;
    if (g_want_probe)
    {
#if defined(_MSC_VER)
        g_want_probe(_ReturnAddress());
#else
        g_want_probe(__builtin_return_address(0));
#endif
    }
}
void want_fast_frame() { g_wants_fast = true; }
void unwant_fast_frame() { g_wants_fast = false; }

void want_frame_at(double time)
{
    if (time < g_wants.at)
        g_wants.at = time;
}

void want_frame_in(double seconds) { want_frame_at(fstate().time + seconds); }

namespace {
void (*g_wake)() = nullptr;
}

void set_wake_hook(void (*wake)()) { g_wake = wake; }

void wake_host()
{
    if (void (*w)() = g_wake)
        w();
}

bool host_wakes() { return g_wake != nullptr; }

namespace {
DragOutHost g_drag_out_host = nullptr;
}

void        set_drag_out_host(DragOutHost host) { g_drag_out_host = host; }
DragOutHost drag_out_host() { return g_drag_out_host; }

namespace {
// Constant-initialisable, so no guard variable and no .init_array entry, and
// nothing for a host that installs none of them to pay beyond the count.
void (*g_frame_tasks[kMaxFrameTaskHooks])() = {};
int g_frame_task_count = 0;
} // namespace

namespace {
// Two pumps may exist in one process: the host's frame loop, and a background
// job's runner (dil/work) while the host draws no frames. The lock keeps them
// from ever running the hooks at the same time -- or one installing a hook while
// the other runs them; recursive, since a hook may end up here again.
std::recursive_mutex g_frame_task_lock;
std::atomic<bool>    g_host_pumping{ false };
} // namespace

void add_frame_task_hook(void (*run)())
{
    if (!run)
        return;
    std::lock_guard<std::recursive_mutex> hold(g_frame_task_lock);
    for (int i = 0; i < g_frame_task_count; ++i)
        if (g_frame_tasks[i] == run)
            return;
    if (g_frame_task_count < kMaxFrameTaskHooks)
    {
        g_frame_tasks[g_frame_task_count++] = run;
        return;
    }
    // Silence here was a request whose answer never came, with nothing to
    // say why (found in an app stage A3, when the fifth hook was UDP's).
    ::dil::log_error("dil", "add_frame_task_hook: more than %d hooks; this one is not installed",
                     kMaxFrameTaskHooks);
}

namespace {
// dil::post()'s drain (dil_after.cpp), set by the first post from whatever
// thread made it -- which is why it is an atomic of its own rather than one of
// the hooks above, whose list only the frame thread may touch.
std::atomic<void (*)()> g_post_drain{ nullptr };
} // namespace

void set_post_drain(void (*drain)()) { g_post_drain.store(drain, std::memory_order_release); }

void run_frame_tasks()
{
    DIL_TRACE("frame tasks");
    std::lock_guard<std::recursive_mutex> hold(g_frame_task_lock);
    if (void (*drain)() = g_post_drain.load(std::memory_order_acquire))
        drain();
    for (int i = 0; i < g_frame_task_count; ++i)
        g_frame_tasks[i]();
}

void set_host_pumping(bool on) { g_host_pumping.store(on, std::memory_order_release); }
bool host_pumping() { return g_host_pumping.load(std::memory_order_acquire); }

bool next_frame_wanted() { return g_wants.next; }

double take_frame_wanted_at()
{
    const double at = g_wants.at;
    g_wants.at      = kNever;
    return at;
}

FrameWants take_frame_wants()
{
    FrameWants w = g_wants;
    w.fast_only  = g_wants_fast && !w.next;
    w.next       = w.next || g_wants_fast;
    g_wants      = FrameWants{};
    g_wants_fast = false;
    return w;
}

namespace detail {
unsigned g_content_revision = 0;
unsigned long long g_flush_skips = 0;
unsigned long long g_sync_skips  = 0;
}

void bump_content_revision() { ++detail::g_content_revision; }

namespace a11y {
static std::atomic<bool> g_names_wanted{ true };
namespace detail {
std::atomic<unsigned> g_names_gen{ 0 };
}

bool names_wanted() { return g_names_wanted.load(std::memory_order_relaxed); }

void set_names_wanted(bool on)
{
    const bool was = g_names_wanted.exchange(on);
    if (on && !was)
        detail::g_names_gen.fetch_add(1, std::memory_order_release);   // worked out again, all of them
}
} // namespace a11y
DrawList& draw_list()                      { return fstate().dl; }

namespace {
bool g_in_frame = false;

struct Deferred
{
    void (*run)(void*);
    void* ctx;
};
std::vector<Deferred>& deferred()
{
    static std::vector<Deferred> d;
    return d;
}
} // namespace

bool in_frame() { return g_in_frame; }

namespace {
std::atomic<EndPaintHook> g_end_paint{ nullptr };
} // namespace

void set_end_paint_hook(EndPaintHook hook) { g_end_paint.store(hook, std::memory_order_release); }

// dil_toast.h's look source and the toast still to be said: here, where every
// program has them, rather than in dil_toast.cpp, which only an app that shows
// a toast links (a theme registers its look whether or not one is shown).
namespace toast {
namespace {
LookSource g_look_source = nullptr;
std::string& unsaid()
{
    static std::string s;
    return s;
}
} // namespace

bool set_look_source(LookSource source)
{
    g_look_source = source;
    return true;
}

Look look()
{
    Look l;
    if (g_look_source)
        g_look_source(l);
    return l;
}

void post_announcement(const std::string& text) { unsaid() = text; }

std::string take_announcement()
{
    std::string s;
    s.swap(unsaid());
    return s;
}
} // namespace toast

namespace {
std::atomic<EndPaintHook> g_frame_grab{ nullptr };
std::atomic<void (*)()>   g_gpu_frame_begin{ nullptr };
} // namespace

void set_frame_grab_hook(EndPaintHook hook) { g_frame_grab.store(hook, std::memory_order_release); }

static std::atomic<EndPaintHook> g_inspect_paint{ nullptr };

void set_inspect_paint_hook(EndPaintHook hook) { g_inspect_paint.store(hook, std::memory_order_release); }

void set_gpu_frame_begin_hook(void (*hook)()) { g_gpu_frame_begin.store(hook, std::memory_order_release); }

void run_gpu_frame_begin_hook()
{
    if (void (*const hook)() = g_gpu_frame_begin.load(std::memory_order_acquire))
        hook();
}

void defer_to_frame(void (*run)(void* ctx), void* ctx)
{
    deferred().push_back(Deferred{ run, ctx });
    want_next_frame();
}

void run_deferred_to_frame()
{
    if (deferred().empty())
        return;
    // Taken first: what runs may defer more, which waits for the next frame.
    std::vector<Deferred> now;
    now.swap(deferred());
    for (const Deferred& d : now)
        d.run(d.ctx);
}

namespace {

// What every frame does, whatever its bounds are: a fresh draw list clipped to
// the display, this frame's clock, and the atlas ready to hand out glyphs.
Frame begin_common(Rect bounds, float scale, input::Session* session)
{
    FrameState& s = fstate();

    font::frame_begin();
    // The app font's size is in dp; this is what it is multiplied by.
    font::set_frame_scale(scale);
    g_in_frame = true;
    sig::set_frame_thread();   // dil::Signal's: what is emitted elsewhere comes here
    // "The next frame", asked for before this one began -- a global written
    // by a posted task the host ran just now, an animation started between
    // frames -- is this one: it builds with what was written. Kept, it was a
    // second full build after every such task (each Bluetooth advert,
    // An app 2026-10-20). A time asked for (`at`) stands.
    g_wants.next = false;
    g_wants_fast = false;
    s.dl.begin(ClipRect{ s.display.x, s.display.y,
                         s.display.x + s.display.w, s.display.y + s.display.h });

    Frame f;
    f.ctx.dl     = &s.dl;
    f.ctx.scale  = scale;
    f.ctx.bounds = bounds;
    f.ctx.dt     = s.dt;
    f.ctx.time   = s.time;
    // Before begin_frame(), which reads it to know which queue to drain.
    f.ctx.session = session;
    input::begin_frame(f.ctx);
    return f;
}

} // namespace

Frame begin_fullscreen(float scale, Rect safe, const char* id)
{
    (void)id;   // no window to name any more; kept so hosts need no edit
    ++g_build_serial;   // frames on screen (dil.h)
    const Rect bounds = (safe.w > 0.0f && safe.h > 0.0f) ? safe : fstate().display;
    Frame f = begin_common(bounds, scale, nullptr);
    f.owns_window = true;
    fast_frame_begin();   // which items fast animations move ("Fast frames")
    return f;
}

Frame begin_region(Rect r, float scale, input::Session* session)
{
    return begin_common(r, scale, session);
}

//-----------------------------------------------------------------------------
// dil::sight (dil.h)
//-----------------------------------------------------------------------------

namespace sight {

namespace {
struct Watch
{
    Item*  item;
    ToldFn told;
    void*  ctx;
    bool   seen;
};
std::vector<Watch>& watches()
{
    static std::vector<Watch> v;
    return v;
}
} // namespace

bool seen(const Item& item)
{
    if (!item.effective_visible())
        return false;
    bool        turned = false;
    const Item* top    = &item;
    for (const Item* it = &item; it; it = it->parent)
    {
        if (it->opacity <= 0.0f)
            return false;
        if (it->transformed())
            turned = true;
        top = it;
    }
    const Rect r = item.frame;
    // Not placed yet, or drawn somewhere its frame does not say.
    if (turned || r.w <= 0.0f || r.h <= 0.0f)
        return true;
    for (const Item* it = item.parent; it; it = it->parent)
    {
        // What clips, and the tree's root: its window.
        if (!it->clips() && it != top)
            continue;
        const Rect& c = it->frame;
        if (c.w <= 0.0f || c.h <= 0.0f)
            continue;
        if (r.x >= c.x + c.w || r.x + r.w <= c.x || r.y >= c.y + c.h || r.y + r.h <= c.y)
            return false;
    }
    return true;
}

void watch(Item* item, ToldFn told, void* ctx)
{
    if (!item || !told)
        return;
    for (Watch& w : watches())
        if (w.ctx == ctx)
        {
            w.item = item;
            w.told = told;
            return;
        }
    watches().push_back({ item, told, ctx, true });
}

void forget(void* ctx)
{
    std::vector<Watch>& v = watches();
    for (size_t i = v.size(); i-- > 0;)
        if (v[i].ctx == ctx)
            v.erase(v.begin() + (ptrdiff_t)i);
}

void look()
{
    std::vector<Watch>& v = watches();
    bool told_any = false;
    // By index: what is told writes a property, and must not be trusted to
    // leave the list alone.
    for (size_t i = 0; i < v.size(); ++i)
    {
        const bool now = seen(*v[i].item);
        if (now == v[i].seen)
            continue;
        v[i].seen = now;
        const ToldFn told = v[i].told;
        void* const  ctx  = v[i].ctx;
        told(ctx, now);
        told_any = true;
    }
    // What was told wrote a property between two builds: the next one reads it.
    if (told_any)
        want_next_frame();
}

} // namespace sight

void end(Frame& f)
{
    // Who can be seen, with the places this frame gave them (dil::sight).
    sight::look();
    const double end_t0 = phase_clock_ms();
    struct EndTimer
    {
        double     t0;
        DrawList*  dl;
        ~EndTimer()
        {
            g_phases.end_ms += phase_clock_ms() - t0;
            if (dl)
            {
                g_phases.verts += dl->vertex_count();
                g_phases.cmds += dl->commands().size();
            }
            ++g_phases.ends;
        }
    } const end_timer{ end_t0, f.ctx.dl };
    // A Timer turned on, or given another interval, after this frame's ticks
    // counts from the next one's (Timer::changed_since_tick_()).
    if (g_timer_restless && g_timer_restless())
        want_next_frame();
    // What is above the whole screen -- an editor's handles and menu -- last.
    overlay::paint(f.ctx);
    // What that left under a mouse at rest is hovered in the next frame's pass.
    hover_follows(f.ctx);
    // Toasts over even that (dil_toast.h), when anything has shown one -- on
    // the app's own screen only (Frame::app_screen). A desktop host ends a
    // frame for each native window too (a Window, a popup menu's); the toast
    // was drawn in every one of them, laid out in its bounds, and kept each
    // redrawing while it showed.
    if (f.app_screen)
        if (const EndPaintHook hook = g_end_paint.load(std::memory_order_acquire))
            hook(f.ctx);
    // The inspector's outline over everything (a debug build's).
    if (const EndPaintHook hook = g_inspect_paint.load(std::memory_order_acquire))
        hook(f.ctx);
    // The glyphs this frame rasterised, one upload per page that changed --
    // before anything below or the host draws (a Vulkan frame would otherwise
    // take them through a submit of their own once its frame is open).
    font::flush_uploads();
    // The list a fast frame may draw again -- closed before the grabs below,
    // which render into lists of their own: while it is still noting, a fast
    // target drawn there would note offsets into the grab's list, and a fast
    // frame would rewrite those vertices of the window's list.
    if (f.owns_window)
        fast_frame_end();
    // Off-screen renders asked for this frame (dil_grab.h).
    if (const EndPaintHook grab = g_frame_grab.load(std::memory_order_acquire))
        grab(f.ctx);
    // The session this frame drained, not whichever one is the default: a host
    // with two trees alive would otherwise clear the other tree's events.
    input::end_frame(f.ctx.session);
    f.owns_window = false;
    g_in_frame    = false;
}

//-----------------------------------------------------------------------------
// String building
//-----------------------------------------------------------------------------

void append(std::string& s, const char* v)        { if (v) s.append(v); }
void append(std::string& s, const std::string& v) { s.append(v); }
void append(std::string& s, bool v)               { s.append(v ? "true" : "false"); }

void append(std::string& s, int v)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%d", v);
    s.append(buf);
}

namespace {

// As JavaScript's String(number) reads: a whole number in full up to 1e21
// (1234567, not %g's 1.23457e+06), and anything else in the fewest digits that
// come back as the same number -- the same float for a float, the same double
// for a double (a .dil's real since dilc review 2026-10-28), so 0.1 + 0.2 is
// "0.30000000000000004", as JavaScript has it.
void append_number(std::string& s, double d, bool as_float)
{
    char buf[48];
    // A whole number in full, while each of its digits is exact: past 2^53
    // (2^24 for a float) "%.0f" wrote 1e21 / 3 as 333333333333333311488,
    // where JavaScript writes the fewest digits that read back, padded with
    // zeros -- 333333333333333300000 -- which the branch below does (dilc
    // review 2026-10-28b).
    const double exact = as_float ? 16777216.0 : 9007199254740992.0;
    if (d <= exact && d >= -exact && d == floor(d))
    {
        snprintf(buf, sizeof(buf), "%.0f", d);
        if (strcmp(buf, "-0") == 0)
            snprintf(buf, sizeof(buf), "0");
    }
    else if (!(d == d))
        snprintf(buf, sizeof(buf), "NaN");
    else if (d == HUGE_VAL || d == -HUGE_VAL)
        snprintf(buf, sizeof(buf), d < 0.0 ? "-Infinity" : "Infinity");
    else
    {
        // The fewest digits, then laid out as JavaScript lays them out: in
        // full from 1e-6 up to 1e21 ("0.00005", not %g's "5e-05"), and past
        // that as "1.5e-7" -- no zero padding the exponent.
        char e[40];
        for (int prec = 1; prec <= 17; ++prec)
        {
            snprintf(e, sizeof(e), "%.*e", prec - 1, d);
            if (as_float ? strtof(e, nullptr) == (float)d : strtod(e, nullptr) == d)
                break;
        }
        const char* p = e;
        std::string out;
        if (*p == '-')
        {
            out += '-';
            ++p;
        }
        std::string digits;
        for (; *p && *p != 'e'; ++p)
            if (*p != '.')
                digits += *p;
        while (digits.size() > 1 && digits.back() == '0')
            digits.pop_back();
        const int n = atoi(p + 1) + 1;   // where the point goes, after `n` digits
        const int k = (int)digits.size();
        if (n > 0 && n <= 21)
            out += k <= n ? digits + std::string((size_t)(n - k), '0')
                          : digits.substr(0, (size_t)n) + "." + digits.substr((size_t)n);
        else if (n > -6 && n <= 0)
            out += "0." + std::string((size_t)-n, '0') + digits;
        else
        {
            out += digits.substr(0, 1);
            if (k > 1)
                out += "." + digits.substr(1);
            out += n - 1 < 0 ? "e-" : "e+";
            out += std::to_string(n - 1 < 0 ? 1 - n : n - 1);
        }
        s.append(out);
        return;
    }
    s.append(buf);
}

} // namespace

void append(std::string& s, float v)  { append_number(s, (double)v, true); }
void append(std::string& s, double v) { append_number(s, v, false); }

// The colour as "#rrggbb" or "#aarrggbb", which is what String(color) gives:
// lowercase "#rrggbb", or "#aarrggbb" when it is not opaque -- the order
// color_from_text() reads back (review 2026-11-01b: "#ABCDEF", alpha dropped).
void append(std::string& s, Color v)
{
    char buf[16];
    const unsigned a = (unsigned)((v.v >> 24) & 0xFFu);
    if (a == 0xFFu)
        snprintf(buf, sizeof(buf), "#%02x%02x%02x", (unsigned)(v.v & 0xFFu), (unsigned)((v.v >> 8) & 0xFFu),
                 (unsigned)((v.v >> 16) & 0xFFu));
    else
        snprintf(buf, sizeof(buf), "#%02x%02x%02x%02x", a, (unsigned)(v.v & 0xFFu), (unsigned)((v.v >> 8) & 0xFFu),
                 (unsigned)((v.v >> 16) & 0xFFu));
    s.append(buf);
}

//-----------------------------------------------------------------------------
// Graphics lifetime
//-----------------------------------------------------------------------------
//
// Here rather than in dil_image.cpp so that a host can say "the context is
// gone" without linking the image machinery: on Android the window is torn down
// and rebuilt on every rotation and every trip through the recents screen, and
// the app should not have to know whether this screen happens to show a
// picture. An Image compares the generation its texture came from with this
// one and uploads again when they differ.

void graphics_lost()
{
    // The backend forgets its program, buffers and textures without calling GL
    // -- there is no context left to call it on -- and the atlas forgets its
    // pages, keeping the pixels so nothing is rasterised twice. The generation
    // the backend counts is the one everything else compares against.
    gpu::lost();
    font::graphics_lost();
}

int graphics_generation() { return gpu::generation(); }

} // namespace dil
