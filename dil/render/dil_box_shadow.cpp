// DIL - box shadows worked out per pixel. See dil_box_shadow.h.
//
// Each shadow is one quad drawn through the BoxShadow variant with the box's
// half size, its blur and its corner radii as the variant's parameters, and
// the quad's uv the point from the box's centre in the coordinates it was
// given in. The shader is registered the first time a shadow is drawn, for
// every backend this build has: the GLSL body from dil_variant_glsl.h, fxc's
// bytecode for Direct3D 11, and dilc's SPIR-V and MSL translations of it.
#include "dil/render/dil_box_shadow.h"

#include "dil/render/dil_variant_glsl.h"

#include <math.h>

#if defined(DIL_HAVE_D3D11)
// fxc's headers are `const BYTE k[] = { ... }`; windows.h's typedef.
typedef unsigned char BYTE;
#include "kPsBoxShadow.h"
#endif
#if defined(DIL_HAVE_VULKAN)
#include "dil_spirv_builtins.h"
#endif
#if defined(DIL_HAVE_METAL)
#include "dil_msl_builtins.h"
#endif

namespace dil {

void use_box_shadow()
{
    static const VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kBoxShadow;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsBoxShadow;
        s.d3d11_size = sizeof kPsBoxShadow;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kBoxShadowFrag;
        s.spirv_size = sizeof gpu::spirv::kBoxShadowFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslBoxShadowFrag;
        s.msl_entry = "dil_BoxShadowFrag";
#endif
        return s;
    }();
    register_variant_shader(Variant::BoxShadow, &v);
}

namespace {

// The quad `a`..`b` through the variant, its uv measured from `centre` -- or,
// with a `hole` strictly inside it, the frame between the two: eight
// triangles sharing whole edges, so no pixel of it is drawn twice or missed
// under a transform.
void quad(DrawList& dl, Vec2 a, Vec2 b, Vec2 centre, const VariantParams& vp, uint32_t color,
          const ClipRect* hole = nullptr)
{
    if (b.x <= a.x || b.y <= a.y || (color >> 24) == 0)
        return;
    use_box_shadow();
    dl.set_variant(Variant::BoxShadow, &vp);
    dl.prim_begin();
    const DrawIdx i  = dl.vtx_index();
    auto          at = [&](float x, float y) { dl.prim_vtx(Vec2(x, y), Vec2(x - centre.x, y - centre.y), color); };
    if (hole && hole->x0 > a.x && hole->y0 > a.y && hole->x1 < b.x && hole->y1 < b.y && !hole->empty())
    {
        dl.prim_reserve(24, 8);
        at(a.x, a.y);
        at(b.x, a.y);
        at(b.x, b.y);
        at(a.x, b.y);
        at(hole->x0, hole->y0);
        at(hole->x1, hole->y0);
        at(hole->x1, hole->y1);
        at(hole->x0, hole->y1);
        for (DrawIdx k = 0; k < 4; ++k)
        {
            const DrawIdx n = (k + 1) & 3;
            dl.prim_idx(i + k);
            dl.prim_idx(i + n);
            dl.prim_idx(i + 4 + n);
            dl.prim_idx(i + k);
            dl.prim_idx(i + 4 + n);
            dl.prim_idx(i + 4 + k);
        }
    }
    else
    {
        dl.prim_reserve(6, 4);
        at(a.x, a.y);
        at(b.x, a.y);
        at(b.x, b.y);
        at(a.x, b.y);
        dl.prim_idx(i);
        dl.prim_idx(i + 1);
        dl.prim_idx(i + 2);
        dl.prim_idx(i);
        dl.prim_idx(i + 2);
        dl.prim_idx(i + 3);
    }
    dl.prim_end();
    dl.set_variant(Variant::None);
}

// A corner of a box grown by `spread`, as CSS box-shadow rounds it: a radius of
// at least the spread gains the spread; a smaller one gains less of it, by
// 1 + (r / spread - 1) cubed, so a square corner stays square. A negative spread
// comes off the radius, down to a square corner.
float spread_radius(float r, float spread)
{
    if (r <= 0.0f)
        return 0.0f;
    if (spread < 0.0f)
        return fmaxf(r + spread, 0.0f);
    if (r >= spread)
        return r + spread;
    const float k = r / spread - 1.0f;
    return r + spread * (1.0f + k * k * k);
}

} // namespace

void draw_rect_shadow(DrawList& dl, const RectShadowSpec& s)
{
    const float w = s.b.x - s.a.x, h = s.b.y - s.a.y;
    if (w <= 0.0f || h <= 0.0f)
        return;
    // The box's own corners as it is drawn with them, then the shadow's shape:
    // the box grown by the spread on every side.
    const Corners r = fit_corners(w, h, s.radii);
    if (s.inset)
    {
        // The hole the light comes through: the box moved by the offset and
        // shrunk by the spread. The shader draws what its Gaussian leaves,
        // inside the box's own outline (uP2, uP3), over the box and one
        // device pixel more for that outline's soft edge.
        const float  px = fmaxf(dl.fringe_px(), 0.001f);
        const float  hw = fmaxf(w * 0.5f - s.spread, 0.0f), hh = fmaxf(h * 0.5f - s.spread, 0.0f);
        const Corners hole = fit_corners(hw * 2.0f, hh * 2.0f,
                                         Corners(spread_radius(r.tl, -s.spread), spread_radius(r.tr, -s.spread),
                                                 spread_radius(r.br, -s.spread), spread_radius(r.bl, -s.spread)));
        const Vec2 c((s.a.x + s.b.x) * 0.5f + s.offset.x, (s.a.y + s.b.y) * 0.5f + s.offset.y);
        VariantParams vp;
        vp.p[0]  = hw;
        vp.p[1]  = hh;
        // No blur is a hard edge here, as CSS draws it: a third of a pixel of
        // sigma is its anti-aliasing, where the outer shadow's half pixel
        // would ring the whole box.
        vp.p[2]  = fmaxf(s.blur * 0.5f, 0.35f * px);
        vp.p[3]  = px;
        vp.p[4]  = hole.tl;
        vp.p[5]  = hole.tr;
        vp.p[6]  = hole.br;
        vp.p[7]  = hole.bl;
        vp.p[8]  = -s.offset.x;
        vp.p[9]  = -s.offset.y;
        vp.p[10] = w * 0.5f;
        vp.p[11] = h * 0.5f;
        vp.p[12] = r.tl;
        vp.p[13] = r.tr;
        vp.p[14] = r.br;
        vp.p[15] = r.bl;
        quad(dl, Vec2(s.a.x - px, s.a.y - px), Vec2(s.b.x + px, s.b.y + px), c, vp, s.color);
        return;
    }
    const Corners grown(spread_radius(r.tl, s.spread), spread_radius(r.tr, s.spread),
                        spread_radius(r.br, s.spread), spread_radius(r.bl, s.spread));
    draw_gaussian_shadow(dl, Vec2(s.a.x - s.spread, s.a.y - s.spread), Vec2(s.b.x + s.spread, s.b.y + s.spread),
                         grown, s.blur, s.offset, s.color);
}

void draw_gaussian_shadow(DrawList& dl, Vec2 a, Vec2 b, Corners radii, float radius, Vec2 offset,
                          uint32_t color, bool covered)
{
    const float hw = (b.x - a.x) * 0.5f, hh = (b.y - a.y) * 0.5f;
    if (hw <= 0.0f || hh <= 0.0f)
        return;
    // The radii the rectangle itself is drawn with, so the shadow has its
    // outline: each held to half the shorter side.
    const Corners r = fit_corners(hw * 2.0f, hh * 2.0f, radii);
    // No blur at all: the shape itself, moved and tinted -- a hard shadow
    // (kBlur of radius 0 is a copy too).
    if (!(radius > 0.0f))
    {
        if ((color >> 24) != 0)
            dl.add_rect_filled(Vec2(a.x + offset.x, a.y + offset.y), Vec2(b.x + offset.x, b.y + offset.y), color, r);
        return;
    }
    // kBlur: sigma is half the radius, never under half a pixel, and the
    // kernel stops at three sigma (kBlurReach radii).
    const float sigma = radius * 0.5f > 0.5f ? radius * 0.5f : 0.5f;
    const float reach = sigma * 3.0f + 1.0f;

    const Vec2 c((a.x + b.x) * 0.5f + offset.x, (a.y + b.y) * 0.5f + offset.y);
    VariantParams vp;
    vp.p[0] = hw;
    vp.p[1] = hh;
    vp.p[2] = sigma;
    vp.p[4] = r.tl;
    vp.p[5] = r.tr;
    vp.p[6] = r.br;
    vp.p[7] = r.bl;
    // What the shape will paint over, opaque: its box, in from each side by
    // what the corners on that side round off (a corner's arc is r (1 - 1 /
    // sqrt 2) in from both its sides at 45 degrees) and by two device pixels
    // more, clear of the shape's own anti-aliased edge.
    ClipRect hole;
    if (covered)
    {
        const float m  = 2.0f * dl.fringe_px();
        const float k  = 0.2929f;
        const float in_l = fmaxf(r.tl, r.bl) * k + m, in_r = fmaxf(r.tr, r.br) * k + m;
        const float in_t = fmaxf(r.tl, r.tr) * k + m, in_b = fmaxf(r.bl, r.br) * k + m;
        hole = ClipRect{ a.x + in_l, a.y + in_t, b.x - in_r, b.y - in_b };
    }
    quad(dl, Vec2(c.x - hw - reach, c.y - hh - reach), Vec2(c.x + hw + reach, c.y + hh + reach), c, vp, color,
         covered ? &hole : nullptr);
}

} // namespace dil
