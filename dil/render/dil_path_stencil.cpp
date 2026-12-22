// DIL - filling a path by stencil and cover. See fill_path_stencil() in
// dil_path.h.
//
// What NanoVG and others do for a shape that is not convex: the
// GPU counts how many times each pixel is wound round, rather than the CPU
// cutting the shape into triangles that do not overlap. Each contour is drawn
// as a fan from its first point into the stencil, every triangle counting one
// up or one down by which way it faces (nonzero) or flipping the lowest bit
// (odd-even), with no colour; a contour that crosses itself, or one inside
// another, needs nothing more. Then a ring a device pixel wide along every
// edge, drawn only where the count is 0 -- the outside half of the
// anti-aliased edge, fading from half the colour on the outline to none --
// and last one rectangle over the whole shape, drawn where the count is not
// 0, which sets it back to 0 for the next.
//
// The cost on the CPU is a fan and a ring: linear in the points, however the
// shape winds. The stencil is a layer's (DrawPass::stencil), so the screen
// never needs one and an app that fills nothing this way allocates none: the
// fill is drawn into a texture of its own the size of its box, at the
// resolution it lands at, and drawn back like any layer.
//
// Its own translation unit, reached only from what dilc writes for a Shape
// with preferredRendererType: Shape.CurveRenderer or a Canvas with
// renderTarget: Canvas.FramebufferObject.
#include "dil/render/dil_path.h"

#include <math.h>

#include <vector>

namespace dil {

namespace {

// `col` with its alpha times `k`.
uint32_t fade(uint32_t col, float k)
{
    const uint32_t a = (uint32_t)((float)(col >> 24) * k + 0.5f);
    return (col & 0x00FFFFFFu) | (a << 24);
}

// The points of contour `ci`, less a last one on top of the first.
int points(const Path& p, int ci, const Vec2*& pts)
{
    pts   = p.contour(ci);
    int n = p.contour_size(ci);
    if (n > 3 && fabsf(pts[0].x - pts[n - 1].x) < kSamePoint && fabsf(pts[0].y - pts[n - 1].y) < kSamePoint)
        --n;
    return n;
}

} // namespace

void fill_path_stencil(DrawList& dl, const Path& p, uint32_t col, FillRule rule)
{
    if ((col >> 24) == 0 || p.empty())
        return;

    Vec2 lo(1e30f, 1e30f), hi(-1e30f, -1e30f);
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const Vec2* pts;
        const int   n = points(p, ci, pts);
        if (n < 3)
            continue;
        for (int i = 0; i < n; ++i)
        {
            lo.x = fminf(lo.x, pts[i].x);
            lo.y = fminf(lo.y, pts[i].y);
            hi.x = fmaxf(hi.x, pts[i].x);
            hi.y = fmaxf(hi.y, pts[i].y);
        }
    }
    if (hi.x <= lo.x || hi.y <= lo.y)
        return;

    // The layer: the shape's box and its fringe, no more of it than the clip
    // shows where the coordinates are the screen's, and at the resolution the
    // transform in force draws it at.
    const float f   = dl.fringe_px();
    ClipRect    box{ floorf(lo.x - f), floorf(lo.y - f), ceilf(hi.x + f), ceilf(hi.y + f) };
    if (dl.transform_flat())
    {
        const ClipRect c = dl.clip();
        box.x0 = fmaxf(box.x0, floorf(c.x0));
        box.y0 = fmaxf(box.y0, floorf(c.y0));
        box.x1 = fminf(box.x1, ceilf(c.x1));
        box.y1 = fminf(box.y1, ceilf(c.y1));
        if (box.empty())
            return;
    }
    const float k  = dl.transform().length_scale();
    int         tw = 0, th = 0;
    if (k > 1.001f || k < 0.999f)
    {
        tw = (int)ceilf((box.x1 - box.x0) * k);
        th = (int)ceilf((box.y1 - box.y0) * k);
        tw = tw < 1 ? 1 : tw;
        th = th < 1 ? 1 : th;
    }
    const int pass = dl.begin_layer(box, tw, th);
    dl.need_stencil(pass);

    const Vec2     uv    = draw_shared().white_uv;
    const uint32_t white = 0xFFFFFFFFu;

    // ---- the count: a fan of each contour, no colour -------------------------
    dl.set_stencil(rule == FillRule::Winding ? StencilMode::FillNonZero : StencilMode::FillEvenOdd);
    dl.prim_begin();
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const Vec2* pts;
        const int   n = points(p, ci, pts);
        if (n < 3)
            continue;
        dl.prim_reserve((size_t)(n - 2) * 3, (size_t)n);
        const DrawIdx base = dl.vtx_index();
        for (int i = 0; i < n; ++i)
            dl.prim_vtx(pts[i], uv, white);
        for (int i = 1; i + 1 < n; ++i)
        {
            dl.prim_idx(base);
            dl.prim_idx(base + (DrawIdx)i);
            dl.prim_idx(base + (DrawIdx)i + 1);
        }
    }
    dl.prim_end();

    // ---- the edge: a ring along every contour, outside the count -------------
    // Three rails: the outline at half the colour, and a half pixel either
    // side at none. Which side is out does not matter: the half inside is
    // where the count is not 0, and is not drawn.
    dl.set_stencil(StencilMode::Fringe);
    dl.prim_begin();
    const float    h    = f * 0.5f;
    const uint32_t mid  = fade(col, 0.5f);
    const uint32_t none = col & 0x00FFFFFFu;
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const Vec2* pts;
        const int   n = points(p, ci, pts);
        if (n < 3)
            continue;
        dl.prim_reserve((size_t)n * 12, (size_t)n * 3);
        const DrawIdx base = dl.vtx_index();
        for (int i = 0; i < n; ++i)
        {
            const Vec2 a = pts[(i + n - 1) % n], b = pts[i], c = pts[(i + 1) % n];
            auto normal = [](Vec2 from, Vec2 to) {
                const float dx = to.x - from.x, dy = to.y - from.y;
                const float l  = sqrtf(dx * dx + dy * dy);
                return l > 1e-12f ? Vec2(-dy / l, dx / l) : Vec2(0.0f, 0.0f);
            };
            const Vec2 n0 = normal(a, b), n1 = normal(b, c);
            Vec2       m((n0.x + n1.x) * 0.5f, (n0.y + n1.y) * 0.5f);
            // A miter, so the ring keeps its width round a corner; no more
            // than four times it at a spike.
            const float d2 = m.x * m.x + m.y * m.y;
            const float s  = d2 > 1e-6f ? fminf(1.0f / d2, 4.0f) : 1.0f;
            m              = Vec2(m.x * s * h, m.y * s * h);
            dl.prim_vtx(Vec2(b.x + m.x, b.y + m.y), uv, none);
            dl.prim_vtx(b, uv, mid);
            dl.prim_vtx(Vec2(b.x - m.x, b.y - m.y), uv, none);
        }
        for (int i = 0; i < n; ++i)
        {
            const DrawIdx l0 = base + (DrawIdx)(i * 3), l1 = base + (DrawIdx)(((i + 1) % n) * 3);
            const DrawIdx q[12] = { l0, l0 + 1, l1 + 1, l0, l1 + 1, l1,
                                    l0 + 1, l0 + 2, l1 + 2, l0 + 1, l1 + 2, l1 + 1 };
            for (DrawIdx v : q)
                dl.prim_idx(v);
        }
    }
    dl.prim_end();

    // ---- the cover: the shape's box, where the count is not 0 ----------------
    dl.set_stencil(rule == FillRule::Winding ? StencilMode::CoverNonZero : StencilMode::CoverEvenOdd);
    dl.add_rect_filled(lo, hi, col);
    dl.set_stencil(StencilMode::None);

    dl.end_layer(pass, EffectParams{}, 1.0f);
}

} // namespace dil
