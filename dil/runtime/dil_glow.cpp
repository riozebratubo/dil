// DIL - RectangularGlow. See dil_glow.h.
//
// A glow is the item's rounded outline, `spread` of the way out to its reach,
// blurred by a Gaussian over the rest: its contours run parallel to the outline
// and it is half strength on the box's edge when there is no spread. Measured
// in the width of one corner cell, that depends on two numbers only -- spread,
// and the corner radius as a share of the reach -- so one small table per pair
// is every such glow there is. A glow is then nine rectangles -- the four
// corners and four sides of the fade, and the flat middle -- each showing the
// part of the table it needs. They go into the draw list like any other shape,
// so a screen's glows are recorded and replayed with the subtree they are in,
// and cost no layer.
#include <math.h>

#include <algorithm>
#include <vector>

#include "dil/render/dil_font.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil.h"

namespace dil {

namespace {

// How finely the table samples the profile. A spread this fine-grained is
// steep at worst by a few texels, which the sampler smooths to about a pixel.
constexpr int kLutSize = 64;

struct Lut
{
    int       spread_q = -1;   // the spread, in hundredths
    int       corner_q = -1;   // the corner over the reach, in 32nds
    // On the atlas's first page when it had room (font::pinned_block()), so a
    // glow is drawn in the same command as the rectangles and the text round
    // it; a texture of its own otherwise.
    int       pinned   = -1;
    TextureId tex      = 0;
    int       gen      = -1;   // the graphics context it was made in
};

// Where a table is this frame: its texture and the map from a position in it
// (0..1 along each axis) to texture coordinates.
struct LutAt
{
    TextureId tex = 0;
    float     u0 = 0.0f, v0 = 0.0f, du = 0.0f, dv = 0.0f;
};

std::vector<Lut>& luts()
{
    static std::vector<Lut> v;
    return v;
}

// The width of a corner cell, in reaches: the quad's corner radius (the reach
// and the corner), or the whole of the fade when that is wider.
float cell_in_reaches(float sp, float corner)
{
    return std::max(1.0f + corner, 2.0f * (1.0f - sp));
}

// erf to 5e-4 (Abramowitz and Stegun 7.1.27), the same in DIL and rdil.
float error_function(float x)
{
    const float a = fabsf(x);
    float       d = 1.0f + a * (0.278393f + a * (0.230389f + a * (0.000972f + a * 0.078108f)));
    d *= d;
    const float v = 1.0f - 1.0f / (d * d);
    return x < 0.0f ? -v : v;
}

// The table, for the spread `sp` and the corner radius `corner` as a share of
// the reach, as bytes: the glow's alpha over one corner of its quad, texel
// (i, j) at i / (N - 1) of the cell from the quad's left edge and j / (N - 1)
// from its top.
void fill_lut(float sp, float corner, uint8_t* out)
{
    const float cell  = cell_in_reaches(sp, corner);
    const float round = (1.0f + corner) / cell;   // the quad's corner radius, in cells
    // How far inside the quad's outline the glow is at half strength; a texel
    // and a half at the least, which is a hard edge.
    const float half = std::max((1.0f - sp) / cell, 1.5f / (float)(kLutSize - 1));
    for (int j = 0; j < kLutSize; ++j)
        for (int i = 0; i < kLutSize; ++i)
        {
            const float s = (float)i / (float)(kLutSize - 1);
            const float t = (float)j / (float)(kLutSize - 1);
            float in = std::min(s, t);
            if (s < round && t < round)
                in = round - hypotf(round - s, round - t);
            // The Gaussian's integral, sigma half / 3.5: nothing left at the outline.
            const float z = 3.5f * (in - half) / half;
            const float u = 0.5f + 0.5f * error_function(z * 0.70710678f);
            out[j * kLutSize + i] = (uint8_t)(std::min(std::max(u, 0.0f), 1.0f) * 255.0f + 0.5f);
        }
}

bool lut_at(const Lut& l, LutAt& out)
{
    if (l.pinned >= 0)
    {
        font::AtlasBlock b;
        if (!font::pinned_block_at(l.pinned, b))
            return false;
        out.tex = b.tex;
        out.u0  = b.u0;
        out.v0  = b.v0;
        out.du  = b.du;
        out.dv  = b.dv;
        return true;
    }
    out.tex = l.tex;
    out.u0  = 0.0f;
    out.v0  = 0.0f;
    out.du  = 1.0f / (float)kLutSize;
    out.dv  = 1.0f / (float)kLutSize;
    return l.tex != 0;
}

bool lut_for(float spread, float corner, LutAt& out)
{
    const int q   = (int)(spread * 100.0f + 0.5f);
    const int k   = (int)(corner * 32.0f + 0.5f);
    const int gen = graphics_generation();

    for (Lut& l : luts())
    {
        if (l.spread_q != q || l.corner_q != k)
            continue;
        // A block of the atlas is re-uploaded with its page; a texture of
        // its own is made again in a new context.
        if (l.pinned < 0 && (l.tex == 0 || l.gen != gen))
        {
            uint8_t px[kLutSize * kLutSize];
            fill_lut((float)q / 100.0f, (float)k / 32.0f, px);
            l.tex = gpu::create_texture(kLutSize, kLutSize, gpu::Format::R8, px);
            l.gen = gen;
        }
        return lut_at(l, out);
    }

    uint8_t px[kLutSize * kLutSize];
    fill_lut((float)q / 100.0f, (float)k / 32.0f, px);
    Lut l;
    l.spread_q = q;
    l.corner_q = k;
    if (!font::pinned_block(kLutSize, kLutSize, px, l.pinned))
    {
        l.pinned = -1;
        l.tex    = gpu::create_texture(kLutSize, kLutSize, gpu::Format::R8, px);
        l.gen    = gen;
    }
    luts().push_back(l);
    return lut_at(luts().back(), out);
}

// The texture coordinate of the table's texel centre for a position `s` in
// 0..1 along it, where the table is.
float lut_u(const LutAt& t, float s)
{
    return t.u0 + (s * (float)(kLutSize - 1) + 0.5f) * t.du;
}
float lut_v(const LutAt& t, float s)
{
    return t.v0 + (s * (float)(kLutSize - 1) + 0.5f) * t.dv;
}

// One axis: where the cells begin and end, and the table position at each end.
struct Span
{
    float at[4];   // cell edges, from the axis's start
    float s[4];    // the table position at each edge; a cell reads s[i]..s[i+1]
    int   cells;
};

Span make_span(float len, float fade)
{
    Span a;
    if (fade * 2.0f < len)
    {
        a.cells = 3;
        a.at[0] = 0.0f; a.at[1] = fade;       a.at[2] = len - fade; a.at[3] = len;
        a.s[0]  = 0.0f; a.s[1]  = 1.0f;       a.s[2]  = 1.0f;       a.s[3]  = 0.0f;
    }
    else
    {
        // The fades meet before either reaches full strength.
        const float mid = len * 0.5f / fade;
        a.cells = 2;
        a.at[0] = 0.0f; a.at[1] = len * 0.5f; a.at[2] = len; a.at[3] = len;
        a.s[0]  = 0.0f; a.s[1]  = mid;        a.s[2]  = 0.0f; a.s[3]  = 0.0f;
    }
    return a;
}

} // namespace

// The quad it draws is its box grown by this on every side: glowRadius and the
// corner radius, which is at most half the shorter side plus glowRadius.
float RectangularGlow::reach() const
{
    const float glow   = std::max(glow_radius, 0.0f);
    const float most   = std::max(std::min(frame.w, frame.h) * 0.5f, 0.0f) + glow;
    const float corner = corner_radius < 0.0f ? glow : std::min(corner_radius, most);
    return glow + corner;
}

float RectangularGlow::paint_outset() const
{
    return visible && color.opaque() ? reach() : 0.0f;
}

void RectangularGlow::paint(const Ctx& c)
{
    if (!visible || glows_off() || !color.opaque() || frame.w <= 0.0f || frame.h <= 0.0f)
        return;
    const float out = reach();
    if (!(out > 0.0f))
    {
        c.dl->add_rect_filled(frame.tl(), frame.br(), color.u32());
        return;
    }
    const float sp = (float)(int)(std::min(std::max(spread, 0.0f), 1.0f) * 100.0f + 0.5f) / 100.0f;
    // The corner's share of the reach, on the table's grid.
    const float corner = (float)(int)((out - std::max(glow_radius, 0.0f)) / out * 32.0f + 0.5f) / 32.0f;
    LutAt       t;
    if (!lut_for(sp, corner, t))
        return;

    const float cell = out * cell_in_reaches(sp, corner);
    const Vec2  from(frame.x - out, frame.y - out);
    const Span  x = make_span(frame.w + 2.0f * out, cell);
    const Span  y = make_span(frame.h + 2.0f * out, cell);
    for (int j = 0; j < y.cells; ++j)
        for (int i = 0; i < x.cells; ++i)
            c.dl->add_image(t.tex, Vec2(from.x + x.at[i], from.y + y.at[j]),
                            Vec2(from.x + x.at[i + 1], from.y + y.at[j + 1]),
                            Vec2(lut_u(t, x.s[i]), lut_v(t, y.s[j])),
                            Vec2(lut_u(t, x.s[i + 1]), lut_v(t, y.s[j + 1])), color.u32());
}

} // namespace dil
