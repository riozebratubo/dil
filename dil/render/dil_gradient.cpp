// DIL - gradients through a shader. See dil_gradient.h.
//
// The ramps live in one RGBA texture, 256 texels wide and a row per gradient
// (the "gradient atlas"), baked from the stops on the CPU and uploaded a row at
// a time when a gradient first appears. A row is reused while its stops stay
// the same, and the least recently used one is given to a new gradient when
// the atlas is full -- a screen has a handful -- but never one a list still to
// be rendered draws from: a frame with more gradients than a texture holds
// gets another texture of rows instead, so none is recoloured under it.
//
// The shader is registered with the draw list the first time a gradient is
// drawn (register_variant_shader), for every backend this build has: the GLSL
// body from dil_variant_glsl.h, fxc's bytecode for Direct3D 11, and dilc's
// SPIR-V and MSL translations of the same GLSL.
#include "dil/render/dil_gradient.h"

#include "dil/render/dil_gpu.h"
#include "dil/render/dil_variant_glsl.h"

#include <math.h>
#include <string.h>

#include <vector>

#if defined(DIL_HAVE_D3D11)
// fxc's headers are `const BYTE k[] = { ... }`; the same typedef windows.h
// makes, without pulling it in.
typedef unsigned char BYTE;
#include "kPsGradient.h"
#endif
#if defined(DIL_HAVE_VULKAN)
#include "dil_spirv_builtins.h"
#endif
#if defined(DIL_HAVE_METAL)
#include "dil_msl_builtins.h"
#endif

namespace dil {

namespace {

constexpr int kW    = 256;
constexpr int kRows = 64;
// Pages the atlas may grow to when a frame draws more distinct gradients than
// one holds: 1024 gradients, a megabyte of ramps.
constexpr int kMaxPages = 16;

struct Row
{
    std::vector<GradientStop> stops;
    uint64_t                  used = 0;   // when it was last asked for
    uint64_t                  list = 0;   // draw_list_begins() then: whose commands sample it
    bool                      live = false;
};

// One texture of kRows ramps.
struct Atlas
{
    std::vector<uint32_t> px;   // kW x kRows, 0xAABBGGRR
    Row                   rows[kRows];
    TextureId             tex = 0;
    int                   gen = -1;    // gpu::generation() it was uploaded in
};

std::vector<Atlas>& pages()
{
    static std::vector<Atlas> p;
    return p;
}

uint64_t g_clock = 0;

uint32_t lerp_col(uint32_t a, uint32_t b, float t)
{
    uint32_t out = 0;
    for (int s = 0; s < 32; s += 8)
    {
        const float x = (float)((a >> s) & 0xFFu), y = (float)((b >> s) & 0xFFu);
        out |= (uint32_t)(x + (y - x) * t + 0.5f) << s;
    }
    return out;
}

// A straight colour, premultiplied.
uint32_t premul(uint32_t c)
{
    const uint32_t a = c >> 24;
    if (a == 255u)
        return c;
    uint32_t out = a << 24;
    for (int s = 0; s < 24; s += 8)
    {
        const uint32_t t = ((c >> s) & 0xFFu) * a + 128u;
        out |= ((t + (t >> 8)) >> 8) << s;
    }
    return out;
}

// The colour at `t`, the stops taken in the order written: premultiplied,
// and between premultiplied stops, as gradient tables are baked -- a stop
// of `transparent` fades its neighbour out instead of greying it. The ramp is
// sampled premultiplied (kGradient), so filtering between texels is right too.
uint32_t colour_at(const GradientStop* s, int n, float t)
{
    if (t <= s[0].at)
        return premul(s[0].col);
    for (int i = 0; i + 1 < n; ++i)
    {
        const float a = s[i].at, b = s[i + 1].at;
        if (t >= a && t <= b)
            return b > a ? lerp_col(premul(s[i].col), premul(s[i + 1].col), (t - a) / (b - a))
                         : premul(s[i + 1].col);
    }
    return premul(s[n - 1].col);
}

void bake(Atlas& a, int row, const GradientStop* s, int n)
{
    uint32_t* line = a.px.data() + (size_t)row * kW;
    for (int x = 0; x < kW; ++x)
        line[x] = colour_at(s, n, (float)x / (float)(kW - 1));
}

bool same(const std::vector<GradientStop>& v, const GradientStop* s, int n)
{
    if ((int)v.size() != n)
        return false;
    for (int i = 0; i < n; ++i)
        if (v[(size_t)i].at != s[i].at || v[(size_t)i].col != s[i].col)
            return false;
    return true;
}

// A page with a texture of this context; false when none can be made.
bool page_ready(Atlas& a)
{
    if (a.px.empty())
        a.px.assign((size_t)kW * kRows, 0u);
    // A new context (or the first): everything goes up again.
    if (a.gen != gpu::generation() || !a.tex)
    {
        a.tex = gpu::create_texture(kW, kRows, gpu::Format::RGBA8, a.px.data());
        a.gen = gpu::generation();
    }
    return a.tex != 0;
}

// A row commands still to be rendered sample: drawn from by the list begun
// last or the one before it (draw_list_begins()). Baking another gradient
// into it would recolour what those commands draw.
bool in_use(const Row& r)
{
    const uint64_t now = draw_list_begins();
    return r.live && r.list + 1 >= now;
}

// The page and row holding these stops, baked and uploaded; false when there
// is no texture to put them in, or every row of every page is in use.
bool row_for(const GradientStop* s, int n, int& page, int& row_out)
{
    std::vector<Atlas>& ps = pages();
    ++g_clock;
    const uint64_t now = draw_list_begins();

    // Already baked.
    for (size_t p = 0; p < ps.size(); ++p)
        for (int r = 0; r < kRows; ++r)
        {
            Row& row = ps[p].rows[r];
            if (row.live && same(row.stops, s, n))
            {
                if (!page_ready(ps[p]))
                    return false;
                row.used = g_clock;
                row.list = now;
                page     = (int)p;
                row_out  = r;
                return true;
            }
        }

    // Somewhere to bake them: a free row, else the least recently used one
    // nothing still to be rendered samples, else a page of its own.
    int bp = -1, br = -1;
    for (size_t p = 0; p < ps.size() && bp < 0; ++p)
        for (int r = 0; r < kRows; ++r)
            if (!ps[p].rows[r].live)
            {
                bp = (int)p;
                br = r;
                break;
            }
    if (bp < 0)
        for (size_t p = 0; p < ps.size(); ++p)
            for (int r = 0; r < kRows; ++r)
            {
                const Row& row = ps[p].rows[r];
                if (!in_use(row) && (bp < 0 || row.used < ps[(size_t)bp].rows[br].used))
                {
                    bp = (int)p;
                    br = r;
                }
            }
    if (bp < 0)
    {
        if ((int)ps.size() >= kMaxPages)
            return false;
        ps.emplace_back();
        bp = (int)ps.size() - 1;
        br = 0;
    }

    Atlas& a = ps[(size_t)bp];
    if (!page_ready(a))
        return false;
    Row& row = a.rows[br];
    row.stops.assign(s, s + n);
    row.used = g_clock;
    row.list = now;
    row.live = true;
    bake(a, br, s, n);
    gpu::update_texture(a.tex, 0, br, kW, 1, gpu::Format::RGBA8, a.px.data() + (size_t)br * kW);
    page    = bp;
    row_out = br;
    return true;
}

const VariantShader& shaders()
{
    static VariantShader v = [] {
        VariantShader s;
        s.glsl = variant_glsl::kGradient;
#if defined(DIL_HAVE_D3D11)
        s.d3d11      = kPsGradient;
        s.d3d11_size = sizeof kPsGradient;
#endif
#if defined(DIL_HAVE_VULKAN)
        s.spirv      = gpu::spirv::kGradientFrag;
        s.spirv_size = sizeof gpu::spirv::kGradientFrag;
#endif
#if defined(DIL_HAVE_METAL)
        s.msl       = gpu::msl::kMslGradientFrag;
        s.msl_entry = "dil_GradientFrag";
#endif
        return s;
    }();
    return v;
}

} // namespace

bool begin_gradient(DrawList& dl, const GradientSpec& g, DrawIdx& mark)
{
    if (!g.stops || g.count <= 0)
        return false;
    int page = -1, row = -1;
    if (!row_for(g.stops, g.count, page, row))
        return false;
    register_variant_shader(Variant::Gradient, &shaders());

    VariantParams vp;
    vp.p[0] = g.kind == GradientKind::Linear ? 0.0f : g.kind == GradientKind::Radial ? 1.0f : 2.0f;
    vp.p[1] = g.spread == GradientSpread::Pad ? 0.0f : g.spread == GradientSpread::Reflect ? 1.0f : 2.0f;
    vp.p[2] = ((float)row + 0.5f) / (float)kRows;
    vp.p[3] = g.angle_deg / 360.0f;

    if (g.kind == GradientKind::Radial)
    {
        // Gradient space: the outer circle is the unit circle at the origin,
        // the ellipse undone; the focus is put through the same map.
        const float r  = g.radius > 1e-6f ? g.radius : 1e-6f;
        const float k  = -g.angle_deg * 3.14159265f / 180.0f;
        const float cs = cosf(k), sn = sinf(k);
        const float sx = g.scale.x > 1e-6f ? g.scale.x : 1e-6f;
        const float sy = g.scale.y > 1e-6f ? g.scale.y : 1e-6f;
        const float dx = g.focal.x - g.center.x, dy = g.focal.y - g.center.y;
        vp.p[4] = (cs * dx - sn * dy) / (r * sx);
        vp.p[5] = (sn * dx + cs * dy) / (r * sy);
        vp.p[6] = g.focal_radius / r;
    }

    dl.push_texture(pages()[(size_t)page].tex);
    dl.set_variant(Variant::Gradient, &vp);
    mark = dl.vtx_index();
    return true;
}

void end_gradient(DrawList& dl, const GradientSpec& g, DrawIdx mark)
{
    // Where each vertex sits in gradient space: an affine map of its
    // position, so interpolating it across a triangle is exact.
    Mat2D m;
    switch (g.kind)
    {
    case GradientKind::Linear:
    {
        const Vec2  d(g.p1.x - g.p0.x, g.p1.y - g.p0.y);
        const float l2 = d.x * d.x + d.y * d.y;
        const float k  = l2 > 1e-12f ? 1.0f / l2 : 0.0f;
        m.a  = d.x * k;
        m.c  = d.y * k;
        m.tx = -(g.p0.x * d.x + g.p0.y * d.y) * k;
        m.b = m.d = m.ty = 0.0f;
        break;
    }
    case GradientKind::Radial:
    {
        const float r  = g.radius > 1e-6f ? g.radius : 1e-6f;
        const float sx = g.scale.x > 1e-6f ? g.scale.x : 1e-6f;
        const float sy = g.scale.y > 1e-6f ? g.scale.y : 1e-6f;
        const Mat2D to = Mat2D::translate(-g.center.x, -g.center.y);
        const Mat2D rot = Mat2D::rotation(-g.angle_deg);
        const Mat2D sc = Mat2D::scaling(1.0f / (r * sx), 1.0f / (r * sy));
        m = sc * rot * to;
        break;
    }
    case GradientKind::Conical:
        // The shader measures counter-clockwise on screen; with y turned up
        // the other way round, its angle is a clockwise one.
        m = Mat2D::translate(-g.center.x, -g.center.y);
        if (g.clockwise)
            m = Mat2D::scaling(1.0f, -1.0f) * m;
        break;
    }
    dl.remap_uv(mark, m);
    dl.set_variant(Variant::None);
    dl.pop_texture();
}

} // namespace dil
