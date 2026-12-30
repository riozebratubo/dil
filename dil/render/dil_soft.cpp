// DIL - the software renderer. See dil_soft.h.
//
// The order of things: pixels and how they are mixed; textures; what a pixel
// of a command is coloured with (the shader variants, on the CPU); the four
// kinds of item; layers and their effects; a frame; and dil::gpu over it all.
//
// Everything is premultiplied, as on a GPU: a colour is 0xAABBGGRR with its
// channels already scaled by its alpha, a texture's texels likewise, and a
// layer's buffer is that same word a pixel.

#ifdef DIL_SOFT

#include "dil/render/dil_soft.h"

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"

#include <math.h>
#include <string.h>

#include <vector>

namespace dil {
namespace soft {

namespace {

//-----------------------------------------------------------------------------
// Pixels
//-----------------------------------------------------------------------------

// x * a / 255, rounded, exactly, for bytes.
inline uint32_t mul8(uint32_t x, uint32_t a)
{
    const uint32_t t = x * a + 128u;
    return (t + (t >> 8)) >> 8;
}

// All four channels of `c` by a / 255, two at a time.
inline uint32_t scale_px(uint32_t c, uint32_t a)
{
    uint32_t rb = (c & 0x00FF00FFu) * a + 0x00800080u;
    rb = ((rb + ((rb >> 8) & 0x00FF00FFu)) >> 8) & 0x00FF00FFu;
    uint32_t ag = ((c >> 8) & 0x00FF00FFu) * a + 0x00800080u;
    ag = (ag + ((ag >> 8) & 0x00FF00FFu)) & 0xFF00FF00u;
    return rb | ag;
}

// Channel by channel, a * b / 255.
inline uint32_t mul_px(uint32_t a, uint32_t b)
{
    if (b == 0xFFFFFFFFu)
        return a;
    return mul8(a & 0xFFu, b & 0xFFu) | (mul8((a >> 8) & 0xFFu, (b >> 8) & 0xFFu) << 8) |
           (mul8((a >> 16) & 0xFFu, (b >> 16) & 0xFFu) << 16) | (mul8(a >> 24, b >> 24) << 24);
}

// `s` over `d`, both premultiplied.
inline uint32_t over(uint32_t d, uint32_t s)
{
    return s + scale_px(d, 255u - (s >> 24));
}

// Between two pixels, t of 256.
inline uint32_t lerp_px(uint32_t a, uint32_t b, uint32_t t)
{
    const uint32_t rb = (((a & 0x00FF00FFu) * (256u - t) + (b & 0x00FF00FFu) * t) >> 8) & 0x00FF00FFu;
    const uint32_t ag = (((a >> 8) & 0x00FF00FFu) * (256u - t) + ((b >> 8) & 0x00FF00FFu) * t) & 0xFF00FF00u;
    return rb | ag;
}

inline uint32_t pack4(float r, float g, float b, float a)
{
    const auto q = [](float v) { return (uint32_t)(v <= 0.0f ? 0.0f : v >= 1.0f ? 255.0f : v * 255.0f + 0.5f); };
    return q(r) | (q(g) << 8) | (q(b) << 16) | (q(a) << 24);
}

inline uint16_t to565(uint32_t c)
{
    return (uint16_t)((((c & 0xFFu) >> 3) << 11) | ((((c >> 8) & 0xFFu) >> 2) << 5) | (((c >> 16) & 0xFFu) >> 3));
}

inline uint32_t from565(uint16_t p)
{
    const uint32_t r = (p >> 11) & 0x1Fu, g = (p >> 5) & 0x3Fu, b = p & 0x1Fu;
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) | 0xFF000000u;
}

inline uint32_t swap_rb(uint32_t c)
{
    return (c & 0xFF00FF00u) | ((c & 0xFFu) << 16) | ((c >> 16) & 0xFFu);
}

// Where a pass is drawn: a target, or a layer's buffer. Coordinates handed to
// the span writers are the buffer's columns and the frame's rows -- `row0` is
// the frame row the buffer's first row is (a band; 0 for a layer).
struct Dest
{
    uint8_t*    px     = nullptr;
    int         stride = 0;
    PixelFormat fmt    = PixelFormat::RGBA8888;
    int         w = 0, h = 0;
    int         row0 = 0;
    int         col0 = 0;               // ...and the frame column its first column is (a band of part of the width)
    int         bpp  = 4;
    float       ox = 0.0f, oy = 0.0f;   // the list's coordinates of the buffer's corner
    uint8_t*    stencil = nullptr;      // w * h, for stencil-then-cover fills; a layer's only
    BlendMode   blend = BlendMode::Normal;

    // Where frame column 0 of frame row `y` would be: the writers add a column's bytes.
    uint8_t* row(int y) const { return px + (ptrdiff_t)(y - row0) * stride - (ptrdiff_t)col0 * bpp; }
};

// A whole pixel's range.
struct Sc
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

std::vector<uint32_t> g_row;     // a row of source pixels being put together
std::vector<uint32_t> g_row2;    // ...and of the destination, read back for a blend mode
std::vector<uint8_t>  g_cov;     // a row of coverage
std::vector<float>    g_accum;   // a polygon's signed areas

void load_row(const Dest& d, int y, int x0, int n, uint32_t* out)
{
    const uint8_t* p = d.row(y);
    switch (d.fmt)
    {
    case PixelFormat::RGBA8888:
        memcpy(out, p + (size_t)x0 * 4, (size_t)n * 4);
        break;
    case PixelFormat::BGRX8888:
    {
        const uint32_t* s = (const uint32_t*)(const void*)(p + (size_t)x0 * 4);
        for (int i = 0; i < n; ++i)
            out[i] = swap_rb(s[i]) | 0xFF000000u;
        break;
    }
    case PixelFormat::RGB565:
    {
        const uint16_t* s = (const uint16_t*)(const void*)(p + (size_t)x0 * 2);
        for (int i = 0; i < n; ++i)
            out[i] = from565(s[i]);
        break;
    }
    }
}

void store_row(const Dest& d, int y, int x0, int n, const uint32_t* in)
{
    uint8_t* p = d.row(y);
    switch (d.fmt)
    {
    case PixelFormat::RGBA8888:
        memcpy(p + (size_t)x0 * 4, in, (size_t)n * 4);
        break;
    case PixelFormat::BGRX8888:
    {
        uint32_t* s = (uint32_t*)(void*)(p + (size_t)x0 * 4);
        for (int i = 0; i < n; ++i)
            s[i] = swap_rb(in[i]) | 0xFF000000u;
        break;
    }
    case PixelFormat::RGB565:
    {
        uint16_t* s = (uint16_t*)(void*)(p + (size_t)x0 * 2);
        for (int i = 0; i < n; ++i)
            s[i] = to565(in[i]);
        break;
    }
    }
}

//-- blend modes ---------------------------------------------------------------
//
// Source-over is done in place by the span writers below. Every other mode
// reads the destination back, a row at a time, and works in floats: they are
// a layer drawn back with layer.blendMode, or a Canvas's composite operation,
// and never most of a frame.

inline float lum3(const float* c) { return c[0] * 0.3f + c[1] * 0.59f + c[2] * 0.11f; }

void clip_color(float* c)
{
    const float l = lum3(c);
    const float n = fminf(fminf(c[0], c[1]), c[2]), x = fmaxf(fmaxf(c[0], c[1]), c[2]);
    if (n < 0.0f)
        for (int i = 0; i < 3; ++i)
            c[i] = l + (c[i] - l) * l / fmaxf(l - n, 0.00001f);
    if (x > 1.0f)
        for (int i = 0; i < 3; ++i)
            c[i] = l + (c[i] - l) * (1.0f - l) / fmaxf(x - l, 0.00001f);
}

void set_lum(const float* c, float l, float* out)
{
    const float dl = l - lum3(c);
    for (int i = 0; i < 3; ++i)
        out[i] = c[i] + dl;
    clip_color(out);
}

inline float sat3(const float* c)
{
    return fmaxf(fmaxf(c[0], c[1]), c[2]) - fminf(fminf(c[0], c[1]), c[2]);
}

void set_sat(const float* c, float s, float* out)
{
    const float n = fminf(fminf(c[0], c[1]), c[2]), x = fmaxf(fmaxf(c[0], c[1]), c[2]);
    for (int i = 0; i < 3; ++i)
        out[i] = x > n ? (c[i] - n) * s / (x - n) : 0.0f;
}

inline float soft_light(float s, float d)
{
    const float dd = d <= 0.25f ? ((16.0f * d - 12.0f) * d + 4.0f) * d : sqrtf(d);
    return s <= 0.5f ? d - (1.0f - 2.0f * s) * d * (1.0f - d) : d + (2.0f * s - 1.0f) * (dd - d);
}
inline float hard_light(float s, float d)
{
    return s <= 0.5f ? 2.0f * s * d : 1.0f - 2.0f * (1.0f - s) * (1.0f - d);
}
inline float dodge(float s, float d)
{
    return d <= 0.0f ? 0.0f : (s < 1.0f ? fminf(1.0f, d / (1.0f - s)) : 1.0f);
}
inline float burn(float s, float d)
{
    return d >= 1.0f ? 1.0f : (s > 0.0f ? 1.0f - fminf(1.0f, (1.0f - d) / s) : 0.0f);
}

// The W3C compositing spec's blend functions, on straight colour: `s` the
// source, `d` the backdrop (dil_variant_glsl.h, kBlendShader).
void blend_fn(BlendMode m, const float* s, const float* d, float* b)
{
    float t[3];
    switch (m)
    {
    case BlendMode::Darken:     for (int i = 0; i < 3; ++i) b[i] = fminf(s[i], d[i]); break;
    case BlendMode::Lighten:    for (int i = 0; i < 3; ++i) b[i] = fmaxf(s[i], d[i]); break;
    case BlendMode::Overlay:    for (int i = 0; i < 3; ++i) b[i] = hard_light(d[i], s[i]); break;
    case BlendMode::SoftLight:  for (int i = 0; i < 3; ++i) b[i] = soft_light(s[i], d[i]); break;
    case BlendMode::HardLight:  for (int i = 0; i < 3; ++i) b[i] = hard_light(s[i], d[i]); break;
    case BlendMode::ColorDodge: for (int i = 0; i < 3; ++i) b[i] = dodge(s[i], d[i]); break;
    case BlendMode::ColorBurn:  for (int i = 0; i < 3; ++i) b[i] = burn(s[i], d[i]); break;
    case BlendMode::Difference: for (int i = 0; i < 3; ++i) b[i] = fabsf(s[i] - d[i]); break;
    case BlendMode::Exclusion:  for (int i = 0; i < 3; ++i) b[i] = s[i] + d[i] - 2.0f * s[i] * d[i]; break;
    case BlendMode::Hue:        set_sat(s, sat3(d), t); set_lum(t, lum3(d), b); break;
    case BlendMode::Saturation: set_sat(d, sat3(s), t); set_lum(t, lum3(d), b); break;
    case BlendMode::Color:      set_lum(s, lum3(d), b); break;
    case BlendMode::Luminosity: set_lum(d, lum3(s), b); break;
    default:                    for (int i = 0; i < 3; ++i) b[i] = s[i]; break;
    }
    for (int i = 0; i < 3; ++i)
        b[i] = b[i] < 0.0f ? 0.0f : (b[i] > 1.0f ? 1.0f : b[i]);
}

inline float factor(BlendFactor f, float sa, float da)
{
    switch (f)
    {
    case BlendFactor::Zero:             return 0.0f;
    case BlendFactor::One:              return 1.0f;
    case BlendFactor::SrcAlpha:         return sa;
    case BlendFactor::OneMinusSrcAlpha: return 1.0f - sa;
    case BlendFactor::DstAlpha:         return da;
    case BlendFactor::OneMinusDstAlpha: break;
    }
    return 1.0f - da;
}

uint32_t blend_px(BlendMode m, uint32_t dst, uint32_t src)
{
    float s[4], d[4], o[4];
    for (int i = 0; i < 4; ++i)
    {
        s[i] = (float)((src >> (i * 8)) & 0xFFu) / 255.0f;
        d[i] = (float)((dst >> (i * 8)) & 0xFFu) / 255.0f;
    }
    BlendFactor fs, fd;
    if (m == BlendMode::Add)
        for (int i = 0; i < 4; ++i)
            o[i] = s[i] + d[i];
    else if (m == BlendMode::Multiply)
    {
        for (int i = 0; i < 3; ++i)
            o[i] = s[i] * d[i] + d[i] * (1.0f - s[3]);
        o[3] = s[3] + d[3] * (1.0f - s[3]);
    }
    else if (m == BlendMode::Screen)
    {
        for (int i = 0; i < 3; ++i)
            o[i] = s[i] + d[i] * (1.0f - s[i]);
        o[3] = s[3] + d[3] * (1.0f - s[3]);
    }
    else if (porter_duff(m, fs, fd))
    {
        const float ks = factor(fs, s[3], d[3]), kd = factor(fd, s[3], d[3]);
        for (int i = 0; i < 4; ++i)
            o[i] = s[i] * ks + d[i] * kd;
    }
    else
    {
        float sc[3], dc[3], b[3];
        for (int i = 0; i < 3; ++i)
        {
            sc[i] = s[3] > 0.0001f ? s[i] / s[3] : 0.0f;
            dc[i] = d[3] > 0.0001f ? d[i] / d[3] : 0.0f;
        }
        blend_fn(m, sc, dc, b);
        for (int i = 0; i < 3; ++i)
            o[i] = (1.0f - d[3]) * s[i] + (1.0f - s[3]) * d[i] + s[3] * d[3] * b[i];
        o[3] = s[3] + d[3] - s[3] * d[3];
    }
    return pack4(o[0], o[1], o[2], o[3]);
}

void span_mode(const Dest& d, int y, int x0, int n, const uint32_t* src)
{
    if ((int)g_row2.size() < n)
        g_row2.resize((size_t)n);
    uint32_t* back = g_row2.data();
    load_row(d, y, x0, n, back);
    for (int i = 0; i < n; ++i)
        back[i] = blend_px(d.blend, back[i], src[i]);
    store_row(d, y, x0, n, back);
}

//-- the span writers ----------------------------------------------------------

// `n` source pixels over the row, from column x0.
void span_pixels(const Dest& d, int y, int x0, int n, const uint32_t* src)
{
    if (n <= 0)
        return;
    if (d.blend != BlendMode::Normal)
    {
        span_mode(d, y, x0, n, src);
        return;
    }
    uint8_t* p = d.row(y);
    switch (d.fmt)
    {
    case PixelFormat::RGBA8888:
    {
        uint32_t* o = (uint32_t*)(void*)(p + (size_t)x0 * 4);
        for (int i = 0; i < n; ++i)
        {
            const uint32_t s = src[i], a = s >> 24;
            if (a == 255u)
                o[i] = s;
            else if (a != 0u || s != 0u)
                o[i] = over(o[i], s);
        }
        break;
    }
    case PixelFormat::BGRX8888:
    {
        uint32_t* o = (uint32_t*)(void*)(p + (size_t)x0 * 4);
        for (int i = 0; i < n; ++i)
        {
            const uint32_t s = src[i], a = s >> 24;
            if (a == 255u)
                o[i] = swap_rb(s);
            else if (a != 0u || s != 0u)
                o[i] = swap_rb(over(swap_rb(o[i]) | 0xFF000000u, s)) | 0xFF000000u;
        }
        break;
    }
    case PixelFormat::RGB565:
    {
        uint16_t* o = (uint16_t*)(void*)(p + (size_t)x0 * 2);
        for (int i = 0; i < n; ++i)
        {
            const uint32_t s = src[i], a = s >> 24;
            if (a == 255u)
                o[i] = to565(s);
            else if (a != 0u || s != 0u)
                o[i] = to565(over(from565(o[i]), s));
        }
        break;
    }
    }
}

// One colour over columns x0..x1 of the row.
void span_solid(const Dest& d, int y, int x0, int x1, uint32_t c)
{
    const int n = x1 - x0;
    if (n <= 0)
        return;
    if (d.blend != BlendMode::Normal)
    {
        if ((int)g_row.size() < n)
            g_row.resize((size_t)n);
        for (int i = 0; i < n; ++i)
            g_row[(size_t)i] = c;
        span_mode(d, y, x0, n, g_row.data());
        return;
    }
    const uint32_t a = c >> 24;
    if (a == 0u && c == 0u)
        return;
    uint8_t* p = d.row(y);
    switch (d.fmt)
    {
    case PixelFormat::RGBA8888:
    {
        uint32_t* o = (uint32_t*)(void*)(p + (size_t)x0 * 4);
        if (a == 255u)
            for (int i = 0; i < n; ++i)
                o[i] = c;
        else
            for (int i = 0; i < n; ++i)
                o[i] = over(o[i], c);
        break;
    }
    case PixelFormat::BGRX8888:
    {
        uint32_t*      o = (uint32_t*)(void*)(p + (size_t)x0 * 4);
        const uint32_t s = swap_rb(c);
        if (a == 255u)
            for (int i = 0; i < n; ++i)
                o[i] = s;
        else
            for (int i = 0; i < n; ++i)
                o[i] = over(o[i] | 0xFF000000u, s) | 0xFF000000u;
        break;
    }
    case PixelFormat::RGB565:
    {
        uint16_t* o = (uint16_t*)(void*)(p + (size_t)x0 * 2);
        if (a == 255u)
        {
            const uint16_t s = to565(c);
            for (int i = 0; i < n; ++i)
                o[i] = s;
        }
        else
            for (int i = 0; i < n; ++i)
                o[i] = to565(over(from565(o[i]), c));
        break;
    }
    }
}

// One colour through a row of coverage (a glyph's, a polygon's).
void span_cover(const Dest& d, int y, int x0, int n, const uint8_t* cov, uint32_t c)
{
    if (n <= 0)
        return;
    if (d.blend != BlendMode::Normal)
    {
        if ((int)g_row.size() < n)
            g_row.resize((size_t)n);
        for (int i = 0; i < n; ++i)
            g_row[(size_t)i] = scale_px(c, cov[i]);
        span_mode(d, y, x0, n, g_row.data());
        return;
    }
    const bool opaque = (c >> 24) == 255u;
    uint8_t*   p      = d.row(y);
    switch (d.fmt)
    {
    case PixelFormat::RGBA8888:
    {
        uint32_t* o = (uint32_t*)(void*)(p + (size_t)x0 * 4);
        for (int i = 0; i < n; ++i)
        {
            const uint32_t k = cov[i];
            if (k == 0u)
                continue;
            o[i] = (k == 255u && opaque) ? c : over(o[i], scale_px(c, k));
        }
        break;
    }
    case PixelFormat::BGRX8888:
    {
        uint32_t*      o = (uint32_t*)(void*)(p + (size_t)x0 * 4);
        const uint32_t s = swap_rb(c);
        for (int i = 0; i < n; ++i)
        {
            const uint32_t k = cov[i];
            if (k == 0u)
                continue;
            o[i] = (k == 255u && opaque) ? s : (over(o[i] | 0xFF000000u, scale_px(s, k)) | 0xFF000000u);
        }
        break;
    }
    case PixelFormat::RGB565:
    {
        uint16_t*      o  = (uint16_t*)(void*)(p + (size_t)x0 * 2);
        const uint16_t s5 = to565(c);
        for (int i = 0; i < n; ++i)
        {
            const uint32_t k = cov[i];
            if (k == 0u)
                continue;
            o[i] = (k == 255u && opaque) ? s5 : to565(over(from565(o[i]), scale_px(c, k)));
        }
        break;
    }
    }
}

//-----------------------------------------------------------------------------
// Textures
//-----------------------------------------------------------------------------

// One level of a mipmap chain: premultiplied RGBA, half the level before each
// way (rounded down, 1 at least).
struct Mip
{
    int                  w = 0, h = 0;
    std::vector<uint8_t> px;
};

// Every level under `px` (w x h, RGBA), each the average of four texels of
// the one before -- right for premultiplied pixels -- down to one texel.
void build_mips(const uint8_t* px, int w, int h, std::vector<Mip>& out)
{
    out.clear();
    const uint8_t* src = px;
    int            sw = w, sh = h;
    while (sw > 1 || sh > 1)
    {
        Mip m;
        m.w = sw > 1 ? sw / 2 : 1;
        m.h = sh > 1 ? sh / 2 : 1;
        m.px.resize((size_t)m.w * (size_t)m.h * 4);
        for (int y = 0; y < m.h; ++y)
        {
            const int y0 = y * 2 < sh ? y * 2 : sh - 1, y1 = y * 2 + 1 < sh ? y * 2 + 1 : sh - 1;
            for (int x = 0; x < m.w; ++x)
            {
                const int      x0 = x * 2 < sw ? x * 2 : sw - 1, x1 = x * 2 + 1 < sw ? x * 2 + 1 : sw - 1;
                const uint8_t* a = src + ((size_t)y0 * (size_t)sw + (size_t)x0) * 4;
                const uint8_t* b = src + ((size_t)y0 * (size_t)sw + (size_t)x1) * 4;
                const uint8_t* c = src + ((size_t)y1 * (size_t)sw + (size_t)x0) * 4;
                const uint8_t* d = src + ((size_t)y1 * (size_t)sw + (size_t)x1) * 4;
                uint8_t*       o = m.px.data() + ((size_t)y * (size_t)m.w + (size_t)x) * 4;
                for (int k = 0; k < 4; ++k)
                    o[k] = (uint8_t)((a[k] + b[k] + c[k] + d[k] + 2) >> 2);
            }
        }
        out.push_back(std::move(m));
        src = out.back().px.data();
        sw  = out.back().w;
        sh  = out.back().h;
    }
}

struct Texture
{
    int                  w = 0, h = 0;
    int                  bpp = 0;   // 1: R8, read as (r, r, r, r); 4: premultiplied RGBA; 0: no texture
    std::vector<uint8_t> px;
    const uint8_t*       view = nullptr;   // the pixels, when they are the caller's (create_texture_view())
    bool                 straight = false; // ...and not premultiplied: texel() does it
    std::vector<Mip>     mips;             // gpu::make_mipmapped(): the levels under it

    const uint8_t* data() const { return view ? view : px.data(); }
};

std::vector<Texture> g_tex;   // by TextureId; [0] is none
bool                 g_ready      = false;
int                  g_generation = 0;
gpu::FrameStats      g_stats;

// What is sampled: a texture, or a layer's buffer. `sw`, `sh`: how many of
// its pixels uv 0..1 spans -- its own size, but for a layer whose box is not a
// whole number of pixels across.
struct Image
{
    const uint8_t* px  = nullptr;
    int            w = 0, h = 0;
    int            bpp = 4;
    float          sw = 0.0f, sh = 0.0f;
    bool           straight = false;   // RGBA not premultiplied (a view of a picture in the program)
    const std::vector<Mip>* mips = nullptr;   // the levels under it, when it has them

    bool ok() const { return px && w > 0 && h > 0; }
};

Image image_of(TextureId t)
{
    Image im;
    if (t != 0 && t < g_tex.size() && g_tex[t].bpp != 0)
    {
        const Texture& x = g_tex[t];
        im.px  = x.data();
        im.w   = x.w;
        im.h   = x.h;
        im.bpp = x.bpp;
        im.straight = x.straight;
        im.sw  = (float)x.w;
        im.sh  = (float)x.h;
        if (!x.mips.empty())
            im.mips = &x.mips;
    }
    return im;
}

inline uint32_t texel(const Image& im, int x, int y)
{
    x = x < 0 ? 0 : (x >= im.w ? im.w - 1 : x);
    y = y < 0 ? 0 : (y >= im.h ? im.h - 1 : y);
    if (im.bpp == 1)
        return (uint32_t)im.px[(size_t)y * (size_t)im.w + (size_t)x] * 0x01010101u;
    uint32_t v;
    memcpy(&v, im.px + ((size_t)y * (size_t)im.w + (size_t)x) * 4, 4);
    if (im.straight && (v >> 24) != 255u)
    {
        // As premultiply_rgba() rounds (dil_draw.cpp), so that a picture read
        // in place is the picture a copy of it would have been.
        const uint32_t a = v >> 24;
        auto           m = [a](uint32_t c) { const uint32_t t = c * a + 128u; return (t + (t >> 8)) >> 8; };
        v = m(v & 0xFFu) | (m((v >> 8) & 0xFFu) << 8) | (m((v >> 16) & 0xFFu) << 16) | (a << 24);
    }
    return v;
}

// The texture at (u, v), filtered between texels and held at its edges, as a
// GPU samples one that is clamped.
uint32_t sample(const Image& im, float u, float v, bool nearest)
{
    if (!im.ok())
        return 0u;
    const float fx = u * im.sw, fy = v * im.sh;
    if (nearest)
        return texel(im, (int)floorf(fx), (int)floorf(fy));
    const float    tx = fx - 0.5f, ty = fy - 0.5f;
    const float    bx = floorf(tx), by = floorf(ty);
    const int      x = (int)bx, y = (int)by;
    const uint32_t wx = (uint32_t)((tx - bx) * 256.0f), wy = (uint32_t)((ty - by) * 256.0f);
    const uint32_t a = lerp_px(texel(im, x, y), texel(im, x + 1, y), wx);
    const uint32_t b = lerp_px(texel(im, x, y + 1), texel(im, x + 1, y + 1), wx);
    return lerp_px(a, b, wy);
}

// Level `i` of a mipmapped image: itself, or one of the levels under it.
inline Image mip_level(const Image& im, int i)
{
    if (i <= 0)
        return im;
    const Mip& m = (*im.mips)[(size_t)i - 1];
    Image      l;
    l.px  = m.px.data();
    l.w   = m.w;
    l.h   = m.h;
    l.bpp = 4;
    l.sw  = im.sw * (float)m.w / (float)im.w;
    l.sh  = im.sh * (float)m.h / (float)im.h;
    return l;
}

// The texture drawn `footprint` texels a pixel: between the two levels whose
// texels are nearest a pixel's size, as a GPU filters trilinearly.
uint32_t sample_mip(const Image& im, float u, float v, float footprint)
{
    if (!im.mips || !(footprint > 1.0f))
        return sample(im, u, v, false);
    const float l  = log2f(footprint);
    const int   n  = (int)im.mips->size();
    int         l0 = (int)l;
    l0 = l0 > n ? n : l0;
    const uint32_t a = sample(mip_level(im, l0), u, v, false);
    if (l0 >= n)
        return a;
    return lerp_px(a, sample(mip_level(im, l0 + 1), u, v, false), (uint32_t)((l - (float)l0) * 256.0f));
}

//-----------------------------------------------------------------------------
// What a pixel is coloured with
//-----------------------------------------------------------------------------
//
// The main shader and its variants (dil_variant_glsl.h), each the same sum on
// the CPU. `col` is what a vertex colour is to them: premultiplied.

struct Shader
{
    Variant      variant = Variant::None;
    const float* p       = nullptr;   // the variant's sixteen numbers
    Image        tex, tex1;
    bool         nearest = false;
    bool         solid   = false;     // the atlas's white texel: the colour as it is
    bool         mip     = false;     // Sampler::Mipmap, over a texture that has its levels
    // How far uv moves from one pixel to the next, across and down: what a
    // distance-field glyph's edge is as wide as.
    float ux = 0.0f, vx = 0.0f, uy = 0.0f, vy = 0.0f;
};

float grad_t(const float* P, float px, float py)
{
    float t = px;
    if (P[0] > 1.5f)
    {
        const float a = atan2f(-py, px) * 0.15915494f - P[3];
        t = a - floorf(a);
    }
    else if (P[0] > 0.5f)
    {
        const float fx = P[4], fy = P[5], fr = P[6];
        const float dx = -fx, dy = -fy;
        const float pdx = px - fx, pdy = py - fy;
        const float dr = 1.0f - fr;
        const float a = dx * dx + dy * dy - dr * dr;
        const float b = pdx * dx + pdy * dy + fr * dr;
        const float c = pdx * pdx + pdy * pdy - fr * fr;
        if (fabsf(a) < 0.00001f)
            t = fabsf(b) > 0.00001f ? c / (2.0f * b) : -100000.0f;
        else
        {
            const float disc = b * b - a * c;
            if (disc < 0.0f)
                t = -100000.0f;
            else
            {
                const float s = sqrtf(disc), t1 = (b + s) / a, t2 = (b - s) / a;
                t = fmaxf(t1, t2);
                if (fr + t * dr < 0.0f)
                    t = fminf(t1, t2);
            }
        }
        if (t > -99999.0f && fr + t * dr < 0.0f)
            t = -100000.0f;
    }
    return t;
}

inline float erf_approx(float x)
{
    const float a = fabsf(x);
    const float t = 1.0f / (1.0f + 0.3275911f * a);
    const float y = ((((1.061405429f * t - 1.453152027f) * t + 1.421413741f) * t - 0.284496736f) * t + 0.254829592f) * t;
    const float r = 1.0f - y * expf(-a * a);
    return x < 0.0f ? -r : r;
}
inline float cdf(float t)
{
    const float v = 0.5f + 0.5f * 1.00270712f * erf_approx(t * 0.70710678f);
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}
inline float inset_of(float d, float r) { return r - sqrtf(fmaxf(r * r - d * d, 0.0f)); }
inline float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float smooth(float e0, float e1, float x)
{
    const float t = clamp01((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}

// The signed distance from (px, py) to a rounded rectangle about (cx, cy),
// half sizes (hx, hy), radii r (tl, tr, br, bl): under 0 inside.
inline float round_box(float px, float py, float cx, float cy, float hx, float hy, const float* r)
{
    float rad = px < cx ? (py < cy ? r[0] : r[3]) : (py < cy ? r[1] : r[2]);
    const float m = hx < hy ? hx : hy;
    rad = rad < 0.0f ? 0.0f : (rad > m ? m : rad);
    const float qx = fabsf(px - cx) - hx + rad, qy = fabsf(py - cy) - hy + rad;
    const float ax = qx > 0.0f ? qx : 0.0f, ay = qy > 0.0f ? qy : 0.0f;
    const float in = qx > qy ? qx : qy;
    return sqrtf(ax * ax + ay * ay) + (in < 0.0f ? in : 0.0f) - rad;
}

uint32_t shade(const Shader& s, float u, float v, uint32_t col)
{
    const float* P = s.p;
    switch (P ? s.variant : Variant::None)
    {
    case Variant::Gradient:
    {
        float t = grad_t(P, u, v);
        if (t < -99999.0f)
            return 0u;
        if (P[1] > 1.5f)
            t = t - floorf(t);
        else if (P[1] > 0.5f)
        {
            const float m = t - 2.0f * floorf(t * 0.5f);
            t = m > 1.0f ? 2.0f - m : m;
        }
        t = clamp01(t);
        return scale_px(sample(s.tex, t * 0.99609375f + 0.001953125f, P[2], false), col >> 24);
    }
    case Variant::RoundClip:
    {
        const float px = u * P[8], py = v * P[9];
        const float d = round_box(px, py, (P[0] + P[2]) * 0.5f, (P[1] + P[3]) * 0.5f, (P[2] - P[0]) * 0.5f,
                                  (P[3] - P[1]) * 0.5f, P + 4);
        const float k = clamp01(0.5f - d / fmaxf(P[10], 0.0001f));
        if (k <= 0.0f)
            return 0u;
        return scale_px(sample(s.tex, u, v, s.nearest), (uint32_t)((float)(col >> 24) * k + 0.5f));
    }
    case Variant::ColorMatrix:
    {
        const uint32_t p = sample(s.tex, u, v, s.nearest);
        const float    pa = (float)(p >> 24) / 255.0f;
        if (pa <= 0.0f)
            return 0u;
        float c[3], o[3];
        for (int i = 0; i < 3; ++i)
            c[i] = (float)((p >> (i * 8)) & 0xFFu) / 255.0f / pa;
        for (int i = 0; i < 3; ++i)
        {
            o[i] = clamp01(P[i * 4] * c[0] + P[i * 4 + 1] * c[1] + P[i * 4 + 2] * c[2] + P[i * 4 + 3]);
            if (P[12] != 1.0f)
                o[i] = powf(o[i], P[12]);
        }
        return mul_px(pack4(o[0] * pa, o[1] * pa, o[2] * pa, pa), col);
    }
    case Variant::OpacityMask:
    {
        const float m = (float)(sample(s.tex1, u * P[10] + P[8], v * P[11] + P[9], false) >> 24) / 255.0f;
        float       k = m;
        if (P[5] < 0.5f)
        {
            k = smooth(P[0], P[1], m) * smooth(P[2], P[3], 1.0f - m);
            if (P[4] > 0.5f)
                k = 1.0f - k;
        }
        return scale_px(mul_px(sample(s.tex, u, v, s.nearest), col), (uint32_t)(clamp01(k) * 255.0f + 0.5f));
    }
    case Variant::InnerShadow:
    {
        const uint32_t src = sample(s.tex1, u, v, false);
        const float    b   = (float)(sample(s.tex, u - P[4], v - P[5], false) >> 24) / 255.0f;
        const float    ia  = P[3] * (1.0f - b);
        const float    sa  = (float)(src >> 24) / 255.0f;
        float          o[3];
        for (int i = 0; i < 3; ++i)
            o[i] = (float)((src >> (i * 8)) & 0xFFu) / 255.0f * (1.0f - ia) + P[i] * ia * sa;
        return mul_px(pack4(o[0], o[1], o[2], sa), col);
    }
    case Variant::Pattern:
    {
        if ((P[0] <= 0.5f && (u < 0.0f || u > 1.0f)) || (P[1] <= 0.5f && (v < 0.0f || v > 1.0f)))
            return 0u;
        return scale_px(sample(s.tex, u - floorf(u), v - floorf(v), s.nearest), col >> 24);
    }
    case Variant::BoxShadow:
    {
        const float hx = P[0], hy = P[1];
        const float sg = fmaxf(P[2], 0.0001f);
        const float y0 = fminf(fmaxf(v - 3.0f * sg, -hy), hy), y1 = fminf(fmaxf(v + 3.0f * sg, -hy), hy);
        const float st = (y1 - y0) / 12.0f;
        float       y = y0 + st * 0.5f, a = 0.0f;
        for (int i = 0; i < 12; ++i)
        {
            const float hl = hx - fmaxf(inset_of(fmaxf(P[4] - hy - y, 0.0f), P[4]), inset_of(fmaxf(y - hy + P[7], 0.0f), P[7]));
            const float hr = hx - fmaxf(inset_of(fmaxf(P[5] - hy - y, 0.0f), P[5]), inset_of(fmaxf(y - hy + P[6], 0.0f), P[6]));
            const float cx = cdf((u + hl) / sg) - cdf((u - hr) / sg);
            const float t  = (v - y) / sg;
            a += cx * expf(-0.5f * t * t) * st;
            y += st;
        }
        a = a * 0.40002228f / sg;
        if (P[3] > 0.0f)
        {
            const float d = round_box(u, v, P[8], P[9], P[10], P[11], P + 12);
            a = (1.0f - a) * clamp01(0.5f - d / fmaxf(P[3], 0.0001f));
        }
        return scale_px(col, (uint32_t)(clamp01(a) * 255.0f + 0.5f));
    }
    case Variant::SdfText:
    {
        const float d  = (float)(sample(s.tex, u, v, false) >> 24) / 255.0f;
        const float dx = (float)(sample(s.tex, u + s.ux, v + s.vx, false) >> 24) / 255.0f - d;
        const float dy = (float)(sample(s.tex, u + s.uy, v + s.vy, false) >> 24) / 255.0f - d;
        const float w  = fmaxf(sqrtf(dx * dx + dy * dy), 0.0001f);
        return scale_px(col, (uint32_t)(clamp01((d - P[0]) / w + 0.5f) * 255.0f + 0.5f));
    }
    default:
        break;
    }
    if (s.solid)
        return col;
    if (s.mip)
    {
        // How many texels a pixel covers, across or down, whichever is more.
        const float ax = s.ux * s.tex.sw, ay = s.vx * s.tex.sh, bx = s.uy * s.tex.sw, by = s.vy * s.tex.sh;
        const float fa = ax * ax + ay * ay, fb = bx * bx + by * by;
        return mul_px(sample_mip(s.tex, u, v, sqrtf(fa > fb ? fa : fb)), col);
    }
    const uint32_t t = sample(s.tex, u, v, s.nearest);
    return s.tex.bpp == 1 ? scale_px(col, t >> 24) : mul_px(t, col);
}

//-----------------------------------------------------------------------------
// A frame's state
//-----------------------------------------------------------------------------

// A layer's buffer: premultiplied RGBA, its box's corner at its first pixel.
struct Surface
{
    std::vector<uint32_t> px;
    std::vector<uint8_t>  stencil;
    std::vector<Mip>      mips;            // layer.mipmap: the levels under it
    int                   w = 0, h = 0;
    bool                  drawn = false;   // false: no room, or nothing to hold
};

struct Frame
{
    const DrawList*               dl = nullptr;
    int                           fb_w = 0, fb_h = 0;
    std::vector<Surface>          surf;      // by pass; [0] unused
    std::vector<std::vector<int>> of_pass;   // each pass's commands
    std::vector<int>              back_by;   // the command drawing each pass back
    std::vector<int>              levels;
    size_t                        bytes = 0;
    bool                          open  = false;
};

Frame  g_frame;
Target g_target;
size_t g_budget     = 0;
size_t g_peak       = 0;
bool   g_said_room  = false;
bool   g_said_glsl  = false;

Image image_of_pass(int pass)
{
    Image im;
    const Frame& f = g_frame;
    if (pass > 0 && (size_t)pass < f.surf.size() && f.surf[(size_t)pass].drawn)
    {
        const Surface&  s = f.surf[(size_t)pass];
        const DrawPass& p = f.dl->passes()[(size_t)pass];
        im.px  = (const uint8_t*)(const void*)s.px.data();
        im.w   = s.w;
        im.h   = s.h;
        im.bpp = 4;
        im.sw  = p.box.x1 - p.box.x0;
        im.sh  = p.box.y1 - p.box.y0;
        if (!s.mips.empty())
            im.mips = &s.mips;
    }
    return im;
}

// The whole pixels of `d` a command may draw: its clip, rounded outward as a
// backend's scissor is (dil_backend_shared.h), inside the buffer and, for the
// screen on a partial frame, inside what the frame redraws.
bool scissor(const Dest& d, const ClipRect& clip, bool screen, Sc& out)
{
    float fx0 = floorf(clip.x0 - d.ox), fx1 = ceilf(clip.x1 - d.ox);
    float fy0 = floorf(clip.y0 - d.oy), fy1 = ceilf(clip.y1 - d.oy);
    const DrawShared& ds = draw_shared();
    if (screen && ds.partial)
    {
        fx0 = fmaxf(fx0, floorf(ds.damage.x0));
        fx1 = fminf(fx1, ceilf(ds.damage.x1));
        fy0 = fmaxf(fy0, floorf(ds.damage.y0));
        fy1 = fminf(fy1, ceilf(ds.damage.y1));
    }
    fx0 = fmaxf(fx0, (float)d.col0);
    fy0 = fmaxf(fy0, (float)d.row0);
    fx1 = fminf(fx1, (float)(d.col0 + d.w));
    fy1 = fminf(fy1, (float)(d.row0 + d.h));
    if (!(fx1 > fx0 && fy1 > fy0))
        return false;
    out.x0 = (int)fx0;
    out.y0 = (int)fy0;
    out.x1 = (int)fx1;
    out.y1 = (int)fy1;
    return true;
}

// The first pixel whose centre is at or past `v`: where a hard edge starts.
inline int edge(float v)
{
    const float c = ceilf(v - 0.5f);
    return c < -1.0e6f ? -1000000 : (c > 1.0e6f ? 1000000 : (int)c);
}

Shader shader_of(const DrawList& dl, const DrawCmd& c)
{
    Shader s;
    s.variant = c.variant;
    if (c.variant != Variant::None && c.vparams >= 0 && (size_t)c.vparams < dl.variant_params().size())
        s.p = dl.variant_params()[(size_t)c.vparams].p;
    else
        s.variant = Variant::None;
    s.nearest = c.sampler == Sampler::Nearest;
    s.tex     = c.tex_pass >= 0 ? image_of_pass(c.tex_pass) : image_of(c.tex);
    s.mip     = s.variant == Variant::None && c.sampler == Sampler::Mipmap && s.tex.mips != nullptr;
    if (c.tex1)
        s.tex1 = image_of_pass(dl.pass_of(c.tex1));
    return s;
}

// Whether items of the command read uv through a map (a gradient, a pattern
// over rectangles and shapes), and the map.
bool uv_mapped(const DrawList& dl, const DrawCmd& c, Mat2D& m)
{
    if (c.uvmap < 0 || (size_t)c.uvmap >= dl.item_uvmaps().size())
        return false;
    m = dl.item_uvmaps()[(size_t)c.uvmap];
    return true;
}

//-----------------------------------------------------------------------------
// Rectangles
//-----------------------------------------------------------------------------

void draw_rects(const DrawList& dl, const DrawCmd& c, const Dest& d, const Sc& sc)
{
    Mat2D      uv;
    const bool mapped = c.variant != Variant::None;
    Shader     sh;
    if (mapped)
    {
        if (!uv_mapped(dl, c, uv))
            return;   // a variant with no map: drawn as nothing
        sh = shader_of(dl, c);
    }
    const std::vector<ItemRect>& rects = dl.item_rects();
    for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count && k < rects.size(); ++k)
    {
        const ItemRect& r = rects[k];
        int x0 = edge(r.x0 - d.ox), x1 = edge(r.x1 - d.ox), y0 = edge(r.y0 - d.oy), y1 = edge(r.y1 - d.oy);
        x0 = x0 < sc.x0 ? sc.x0 : x0;
        y0 = y0 < sc.y0 ? sc.y0 : y0;
        x1 = x1 > sc.x1 ? sc.x1 : x1;
        y1 = y1 > sc.y1 ? sc.y1 : y1;
        if (x1 <= x0 || y1 <= y0)
            continue;
        if (!mapped)
        {
            for (int y = y0; y < y1; ++y)
                span_solid(d, y, x0, x1, r.col);
            continue;
        }
        const int n = x1 - x0;
        if ((int)g_row.size() < n)
            g_row.resize((size_t)n);
        for (int y = y0; y < y1; ++y)
        {
            const float py = (float)y + 0.5f + d.oy;
            for (int i = 0; i < n; ++i)
            {
                const Vec2 t = uv.map(Vec2((float)(x0 + i) + 0.5f + d.ox, py));
                g_row[(size_t)i] = shade(sh, t.x, t.y, r.col);
            }
            span_pixels(d, y, x0, n, g_row.data());
        }
    }
}

//-----------------------------------------------------------------------------
// Glyphs and pictures
//-----------------------------------------------------------------------------

void draw_quads(const DrawList& dl, const DrawCmd& c, const Dest& d, const Sc& sc)
{
    Shader     sh = shader_of(dl, c);
    Mat2D      uvm;
    const bool mapped = uv_mapped(dl, c, uvm);
    if (c.uvmap == -2)
        return;
    const std::vector<ItemQuad>& quads = dl.item_quads();
    for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count && k < quads.size(); ++k)
    {
        const ItemQuad& q = quads[k];
        const float     qx0 = q.x0 - d.ox, qy0 = q.y0 - d.oy;
        int x0 = edge(qx0), x1 = edge(q.x1 - d.ox), y0 = edge(qy0), y1 = edge(q.y1 - d.oy);
        x0 = x0 < sc.x0 ? sc.x0 : x0;
        y0 = y0 < sc.y0 ? sc.y0 : y0;
        x1 = x1 > sc.x1 ? sc.x1 : x1;
        y1 = y1 > sc.y1 ? sc.y1 : y1;
        if (x1 <= x0 || y1 <= y0)
            continue;
        const int   n  = x1 - x0;
        const float du = (q.u1 - q.u0) / (q.x1 - q.x0), dv = (q.v1 - q.v0) / (q.y1 - q.y0);
        const float u_at = q.u0 + ((float)x0 + 0.5f - qx0) * du;   // at the first pixel's centre

        // A glyph where its bitmap's texels are the pixels: the atlas's rows
        // are the coverage, as they are.
        if (sh.variant == Variant::None && !mapped && sh.tex.ok() && sh.tex.bpp == 1)
        {
            const float tx = u_at * sh.tex.sw - 0.5f, sx = du * sh.tex.sw, sy = dv * sh.tex.sh;
            const float rx = floorf(tx + 0.5f);
            if (fabsf(sx - 1.0f) < 1e-3f && fabsf(sy - 1.0f) < 1e-3f && fabsf(tx - rx) < 1e-2f)
            {
                const float ty  = (q.v0 + ((float)y0 + 0.5f - qy0) * dv) * sh.tex.sh - 0.5f;
                const float ry  = floorf(ty + 0.5f);
                const int   ix = (int)rx, iy = (int)ry;
                if (fabsf(ty - ry) < 1e-2f && ix >= 0 && iy >= 0 && ix + n <= sh.tex.w && iy + (y1 - y0) <= sh.tex.h)
                {
                    for (int y = y0; y < y1; ++y)
                        span_cover(d, y, x0, n, sh.tex.px + (size_t)(iy + (y - y0)) * (size_t)sh.tex.w + (size_t)ix, q.col);
                    continue;
                }
            }
        }

        if ((int)g_row.size() < n)
            g_row.resize((size_t)n);
        sh.ux = du; sh.vx = 0.0f; sh.uy = 0.0f; sh.vy = dv;
        for (int y = y0; y < y1; ++y)
        {
            const float v = q.v0 + ((float)y + 0.5f - qy0) * dv;
            if (mapped)
            {
                const float py = (float)y + 0.5f + d.oy;
                for (int i = 0; i < n; ++i)
                {
                    const Vec2 t = uvm.map(Vec2((float)(x0 + i) + 0.5f + d.ox, py));
                    g_row[(size_t)i] = shade(sh, t.x, t.y, q.col);
                }
            }
            else
            {
                float u = u_at;
                for (int i = 0; i < n; ++i, u += du)
                    g_row[(size_t)i] = shade(sh, u, v, q.col);
            }
            span_pixels(d, y, x0, n, g_row.data());
        }
    }
}

//-----------------------------------------------------------------------------
// Shapes
//-----------------------------------------------------------------------------

// A brush's colour at a pixel centre, in the list's coordinates.
uint32_t brush_at(const DrawList& dl, const ItemBrush& br, float x, float y)
{
    const std::vector<GradientStop>& st = dl.item_stops();
    if (br.count == 0 || (size_t)br.first + br.count > st.size())
        return 0u;
    const GradientStop* s = st.data() + br.first;
    const float         t = br.tx * x + br.ty * y + br.t0;
    if (br.count == 1 || t <= s[0].at)
        return s[0].col;
    for (uint32_t i = 1; i < br.count; ++i)
    {
        if (t > s[i].at)
            continue;
        const float lo = s[i - 1].at, hi = s[i].at;
        const float k  = hi > lo ? (t - lo) / (hi - lo) : 1.0f;
        return lerp_px(s[i - 1].col, s[i].col, (uint32_t)(clamp01(k) * 256.0f));
    }
    return s[br.count - 1].col;
}

// A rounded rectangle and its border: each pixel's share of the box is its
// distance to the outline, a pixel wide, and of the inside its distance to the
// outline a border's width in.
void draw_round_rect(const DrawList& dl, const DrawCmd& c, const ItemShape& s, const Dest& d, const Sc& sc)
{
    const float bx0 = s.x0 - d.ox, by0 = s.y0 - d.oy, bx1 = s.x1 - d.ox, by1 = s.y1 - d.oy;
    int x0 = (int)floorf(bx0), x1 = (int)ceilf(bx1), y0 = (int)floorf(by0), y1 = (int)ceilf(by1);
    x0 = x0 < sc.x0 ? sc.x0 : x0;
    y0 = y0 < sc.y0 ? sc.y0 : y0;
    x1 = x1 > sc.x1 ? sc.x1 : x1;
    y1 = y1 > sc.y1 ? sc.y1 : y1;
    if (x1 <= x0 || y1 <= y0)
        return;

    const float cx = (bx0 + bx1) * 0.5f, cy = (by0 + by1) * 0.5f;
    const float hx = (bx1 - bx0) * 0.5f, hy = (by1 - by0) * 0.5f;
    const bool  border = s.border > 0.0f && s.border_col != 0u;
    float       ri[4];
    for (int i = 0; i < 4; ++i)
        ri[i] = fmaxf(s.r[i] - s.border, 0.0f);
    const float ihx = hx - s.border, ihy = hy - s.border;

    const ItemBrush* br = nullptr;
    if (s.brush >= 0 && (size_t)s.brush < dl.item_brushes().size())
        br = &dl.item_brushes()[(size_t)s.brush];
    Mat2D      uvm;
    Shader     sh;
    const bool mapped = c.variant != Variant::None;
    if (mapped)
    {
        if (!uv_mapped(dl, c, uvm))
            return;
        sh = shader_of(dl, c);
    }
    const bool flat = !br && !mapped;   // one colour inside

    // What a pixel is: the fill by its share of the inside, the border by
    // what is left of its share of the box.
    auto pixel = [&](int x, int y) -> uint32_t {
        const float px = (float)x + 0.5f, py = (float)y + 0.5f;
        const float co = clamp01(0.5f - round_box(px, py, cx, cy, hx, hy, s.r));
        if (co <= 0.0f)
            return 0u;
        uint32_t fill = s.col;
        if (br)
            fill = brush_at(dl, *br, px + d.ox, py + d.oy);
        else if (mapped)
        {
            const Vec2 t = uvm.map(Vec2(px + d.ox, py + d.oy));
            fill = shade(sh, t.x, t.y, s.col);
        }
        if (!border)
            return scale_px(fill, (uint32_t)(co * 255.0f + 0.5f));
        const float ci = ihx > 0.0f && ihy > 0.0f ? clamp01(0.5f - round_box(px, py, cx, cy, ihx, ihy, ri)) : 0.0f;
        const float cb = co > ci ? co - ci : 0.0f;
        return scale_px(fill, (uint32_t)(ci * 255.0f + 0.5f)) + scale_px(s.border_col, (uint32_t)(cb * 255.0f + 0.5f));
    };

    // Past the corners and the border a row is one colour across its middle.
    const float lz = fmaxf(s.r[0], s.r[3]) + s.border + 1.0f, rz = fmaxf(s.r[1], s.r[2]) + s.border + 1.0f;
    int         mx0 = (int)ceilf(bx0 + lz), mx1 = (int)floorf(bx1 - rz);
    mx0 = mx0 < x0 ? x0 : mx0;
    mx1 = mx1 > x1 ? x1 : mx1;
    const int n = x1 - x0;
    if ((int)g_row.size() < n)
        g_row.resize((size_t)n);

    for (int y = y0; y < y1; ++y)
    {
        if (flat && mx1 > mx0)
        {
            for (int x = x0; x < mx0; ++x)
                g_row[(size_t)(x - x0)] = pixel(x, y);
            span_pixels(d, y, x0, mx0 - x0, g_row.data());
            span_solid(d, y, mx0, mx1, pixel(mx0, y));
            for (int x = mx1; x < x1; ++x)
                g_row[(size_t)(x - mx1)] = pixel(x, y);
            span_pixels(d, y, mx1, x1 - mx1, g_row.data());
        }
        else
        {
            for (int x = x0; x < x1; ++x)
                g_row[(size_t)(x - x0)] = pixel(x, y);
            span_pixels(d, y, x0, n, g_row.data());
        }
    }
}

// One edge of a polygon into the rows it crosses: the signed area it leaves
// to its right in each pixel, which summed along a row is how much of every
// pixel is inside. `a` is w + 2 across, its rows the buffer's y0 onward.
void accumulate_edge(float* a, int w, int h, float ax, float ay, float bx, float by)
{
    if (ay == by)
        return;
    float dir = 1.0f;
    if (ay > by)
    {
        float t = ax; ax = bx; bx = t;
        t = ay; ay = by; by = t;
        dir = -1.0f;
    }
    if (by <= 0.0f || ay >= (float)h)
        return;
    const float dxdy   = (bx - ax) / (by - ay);
    const int   y_from = ay < 0.0f ? 0 : (int)ay;
    const int   y_to   = by < (float)h ? (int)ceilf(by) : h;
    const float fw     = (float)w;
    for (int y = y_from; y < y_to; ++y)
    {
        float* line = a + (size_t)y * (size_t)(w + 2);
        const float top = (float)y > ay ? (float)y : ay;
        const float bot = (float)(y + 1) < by ? (float)(y + 1) : by;
        const float dy  = bot - top;
        // Each row from the edge itself, not from the row above: a band of
        // the frame then holds the pixels the whole frame would.
        const float x   = ax + (top - ay) * dxdy;
        const float xn  = ax + (bot - ay) * dxdy;
        const float dd  = dy * dir;
        // Held to the buffer: an edge left of it covers the whole row from
        // its first pixel, one right of it nothing that is kept.
        const float xa = x < 0.0f ? 0.0f : (x > fw ? fw : x);
        const float xb = xn < 0.0f ? 0.0f : (xn > fw ? fw : xn);
        const float lo = xa < xb ? xa : xb, hi = xa < xb ? xb : xa;
        const float lof = floorf(lo);
        const int   li  = (int)lof;
        const float hic = ceilf(hi);
        const int   hi_i = (int)hic;
        if (hi_i <= li + 1)
        {
            const float xmf = 0.5f * (xa + xb) - lof;
            line[li] += dd - dd * xmf;
            line[li + 1] += dd * xmf;
        }
        else
        {
            const float s   = 1.0f / (hi - lo);
            const float x0f = lo - lof;
            const float a0  = 0.5f * s * (1.0f - x0f) * (1.0f - x0f);
            const float x1f = hi - hic + 1.0f;
            const float am  = 0.5f * s * x1f * x1f;
            line[li] += dd * a0;
            if (hi_i == li + 2)
                line[li + 1] += dd * (1.0f - a0 - am);
            else
            {
                const float a1 = s * (1.5f - x0f);
                line[li + 1] += dd * (a1 - a0);
                for (int xi = li + 2; xi < hi_i - 1; ++xi)
                    line[xi] += dd * s;
                const float a2 = a1 + (float)(hi_i - li - 3) * s;
                line[hi_i - 1] += dd * (1.0f - a2 - am);
            }
            line[hi_i] += dd * am;
        }
    }
}

void draw_poly(const DrawList& dl, const DrawCmd& c, const ItemShape& s, const Dest& d, const Sc& sc)
{
    const std::vector<Vec2>& pts = dl.item_points();
    if (s.count < 3 || (size_t)s.first + s.count > pts.size())
        return;
    int x0 = (int)floorf(s.x0 - d.ox), x1 = (int)ceilf(s.x1 - d.ox);
    int y0 = (int)floorf(s.y0 - d.oy), y1 = (int)ceilf(s.y1 - d.oy);
    x0 = x0 < sc.x0 ? sc.x0 : x0;
    y0 = y0 < sc.y0 ? sc.y0 : y0;
    x1 = x1 > sc.x1 ? sc.x1 : x1;
    y1 = y1 > sc.y1 ? sc.y1 : y1;
    if (x1 <= x0 || y1 <= y0)
        return;
    const int w = x1 - x0, h = y1 - y0;
    g_accum.assign((size_t)(w + 2) * (size_t)h, 0.0f);
    const Vec2* p  = pts.data() + s.first;
    const float ox = d.ox + (float)x0, oy = d.oy + (float)y0;
    for (uint32_t i = 0, j = s.count - 1; i < s.count; j = i++)
        accumulate_edge(g_accum.data(), w, h, p[j].x - ox, p[j].y - oy, p[i].x - ox, p[i].y - oy);

    const ItemBrush* br = nullptr;
    if (s.brush >= 0 && (size_t)s.brush < dl.item_brushes().size())
        br = &dl.item_brushes()[(size_t)s.brush];
    Mat2D      uvm;
    Shader     sh;
    const bool mapped = c.variant != Variant::None;
    if (mapped)
    {
        if (!uv_mapped(dl, c, uvm))
            return;
        sh = shader_of(dl, c);
    }
    if ((int)g_cov.size() < w)
        g_cov.resize((size_t)w);
    if ((br || mapped) && (int)g_row.size() < w)
        g_row.resize((size_t)w);
    for (int y = 0; y < h; ++y)
    {
        const float* line = g_accum.data() + (size_t)y * (size_t)(w + 2);
        float        acc  = 0.0f;
        bool         any  = false;
        for (int x = 0; x < w; ++x)
        {
            acc += line[x];
            float k = acc < 0.0f ? -acc : acc;
            if (s.even_odd)
            {
                // Odd windings in, even out: a triangle wave over the count.
                k = k - 2.0f * floorf(k * 0.5f);
                k = k > 1.0f ? 2.0f - k : k;
            }
            k = k > 1.0f ? 1.0f : k;
            const uint8_t v = (uint8_t)(k * 255.0f + 0.5f);
            g_cov[(size_t)x] = v;
            any |= v != 0;
        }
        if (!any)
            continue;
        if (!br && !mapped)
        {
            span_cover(d, y0 + y, x0, w, g_cov.data(), s.col);
            continue;
        }
        const float py = (float)(y0 + y) + 0.5f + d.oy;
        for (int x = 0; x < w; ++x)
        {
            const uint32_t k = g_cov[(size_t)x];
            if (k == 0u)
            {
                g_row[(size_t)x] = 0u;
                continue;
            }
            const float px = (float)(x0 + x) + 0.5f + d.ox;
            uint32_t    fill;
            if (br)
                fill = brush_at(dl, *br, px, py);
            else
            {
                const Vec2 t = uvm.map(Vec2(px, py));
                fill = shade(sh, t.x, t.y, s.col);
            }
            g_row[(size_t)x] = scale_px(fill, k);
        }
        span_pixels(d, y0 + y, x0, w, g_row.data());
    }
}

void draw_shapes(const DrawList& dl, const DrawCmd& c, const Dest& d, const Sc& sc)
{
    if (c.uvmap == -2)
        return;
    const std::vector<ItemShape>& shapes = dl.item_shapes();
    for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count && k < shapes.size(); ++k)
    {
        const ItemShape& s = shapes[k];
        if (s.kind == ItemShape::RoundRect)
            draw_round_rect(dl, c, s, d, sc);
        else
            draw_poly(dl, c, s, d, sc);
    }
}

//-----------------------------------------------------------------------------
// Meshes
//-----------------------------------------------------------------------------

inline int64_t orient(int64_t ax, int64_t ay, int64_t bx, int64_t by, int64_t cx, int64_t cy)
{
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

// One triangle, as a GPU fills it: a pixel whose centre is inside, an edge
// shared by two triangles drawn once (the top-left rule, in 1/256 pixels).
void draw_triangle(const Dest& d, const Sc& sc, const Shader& sh, const DrawVert& va, const DrawVert& vb_,
                   const DrawVert& vc_, StencilMode stencil)
{
    const DrawVert* a = &va;
    const DrawVert* b = &vb_;
    const DrawVert* c = &vc_;
    const float     k = 256.0f;
    const auto      fix = [&](float v) {
        const float t = v * k;
        return (int64_t)(t < -1.0e9f ? -1.0e9f : (t > 1.0e9f ? 1.0e9f : t + (t < 0.0f ? -0.5f : 0.5f)));
    };
    int64_t ax = fix(a->pos.x - d.ox), ay = fix(a->pos.y - d.oy);
    int64_t bx = fix(b->pos.x - d.ox), by = fix(b->pos.y - d.oy);
    int64_t cx = fix(c->pos.x - d.ox), cy = fix(c->pos.y - d.oy);
    int64_t area = orient(ax, ay, bx, by, cx, cy);
    if (area == 0)
        return;
    const bool front = area > 0;
    if (!front)
    {
        const DrawVert* t = b; b = c; c = t;
        int64_t         u = bx; bx = cx; cx = u;
        u = by; by = cy; cy = u;
        area = -area;
    }
    int64_t minx = ax < bx ? (ax < cx ? ax : cx) : (bx < cx ? bx : cx);
    int64_t maxx = ax > bx ? (ax > cx ? ax : cx) : (bx > cx ? bx : cx);
    int64_t miny = ay < by ? (ay < cy ? ay : cy) : (by < cy ? by : cy);
    int64_t maxy = ay > by ? (ay > cy ? ay : cy) : (by > cy ? by : cy);
    int x0 = (int)((minx + 127) >> 8), x1 = (int)((maxx + 128) >> 8) + 1;
    int y0 = (int)((miny + 127) >> 8), y1 = (int)((maxy + 128) >> 8) + 1;
    x0 = x0 < sc.x0 ? sc.x0 : x0;
    y0 = y0 < sc.y0 ? sc.y0 : y0;
    x1 = x1 > sc.x1 ? sc.x1 : x1;
    y1 = y1 > sc.y1 ? sc.y1 : y1;
    if (x1 <= x0 || y1 <= y0)
        return;

    // An edge that is the top or the left of the triangle owns the pixels on
    // it; the others do not.
    const auto bias = [](int64_t x0_, int64_t y0_, int64_t x1_, int64_t y1_) -> int64_t {
        const int64_t dx = x1_ - x0_, dy = y1_ - y0_;
        return (dy < 0 || (dy == 0 && dx > 0)) ? 0 : -1;
    };
    const int64_t b0 = bias(bx, by, cx, cy), b1 = bias(cx, cy, ax, ay), b2 = bias(ax, ay, bx, by);
    const double  inv = 1.0 / (double)area;

    float ca[4], cb[4], cc[4];
    for (int i = 0; i < 4; ++i)
    {
        ca[i] = (float)((a->col >> (i * 8)) & 0xFFu);
        cb[i] = (float)((b->col >> (i * 8)) & 0xFFu);
        cc[i] = (float)((c->col >> (i * 8)) & 0xFFu);
    }
    const bool one_col = a->col == b->col && b->col == c->col;

    const int n = x1 - x0;
    if ((int)g_row.size() < n)
        g_row.resize((size_t)n);
    for (int y = y0; y < y1; ++y)
    {
        const int64_t py = ((int64_t)y << 8) + 128;
        const int64_t px = ((int64_t)x0 << 8) + 128;
        int64_t       w0 = orient(bx, by, cx, cy, px, py);
        int64_t       w1 = orient(cx, cy, ax, ay, px, py);
        int64_t       w2 = orient(ax, ay, bx, by, px, py);
        const int64_t s0 = -(cy - by) * 256, s1 = -(ay - cy) * 256, s2 = -(by - ay) * 256;
        int           first = -1, last = -1;
        for (int x = x0; x < x1; ++x, w0 += s0, w1 += s1, w2 += s2)
        {
            if (((w0 + b0) | (w1 + b1) | (w2 + b2)) < 0)
            {
                if (first >= 0)
                    break;   // convex: past the far edge
                continue;
            }
            if (first < 0)
                first = x;
            last = x;
            if (stencil == StencilMode::FillNonZero || stencil == StencilMode::FillEvenOdd)
            {
                if (d.stencil)
                {
                    uint8_t& st = d.stencil[(size_t)(y - d.row0) * (size_t)d.w + (size_t)x];
                    st = stencil == StencilMode::FillEvenOdd ? (uint8_t)(st ^ 1u) : (uint8_t)(st + (front ? 1 : 255));
                }
                g_row[(size_t)(x - x0)] = 0u;
                continue;
            }
            if (stencil != StencilMode::None && d.stencil)
            {
                uint8_t& st = d.stencil[(size_t)(y - d.row0) * (size_t)d.w + (size_t)x];
                bool     pass = true;
                if (stencil == StencilMode::Fringe)
                    pass = st == 0;
                else if (stencil == StencilMode::CoverNonZero)
                {
                    pass = st != 0;
                    st   = 0;
                }
                else
                {
                    pass = (st & 1u) != 0;
                    st   = (uint8_t)(st & ~1u);
                }
                if (!pass)
                {
                    g_row[(size_t)(x - x0)] = 0u;
                    continue;
                }
            }
            const float l0 = (float)((double)w0 * inv), l1 = (float)((double)w1 * inv);
            const float l2 = 1.0f - l0 - l1;
            uint32_t    col = a->col;
            if (!one_col)
                col = (uint32_t)(ca[0] * l0 + cb[0] * l1 + cc[0] * l2 + 0.5f) |
                      ((uint32_t)(ca[1] * l0 + cb[1] * l1 + cc[1] * l2 + 0.5f) << 8) |
                      ((uint32_t)(ca[2] * l0 + cb[2] * l1 + cc[2] * l2 + 0.5f) << 16) |
                      ((uint32_t)(ca[3] * l0 + cb[3] * l1 + cc[3] * l2 + 0.5f) << 24);
            if (sh.solid)
                g_row[(size_t)(x - x0)] = col;
            else
                g_row[(size_t)(x - x0)] = shade(sh, a->uv.x * l0 + b->uv.x * l1 + c->uv.x * l2,
                                                a->uv.y * l0 + b->uv.y * l1 + c->uv.y * l2, col);
        }
        if (first >= 0)
            span_pixels(d, y, first, last - first + 1, g_row.data() + (first - x0));
    }
}

// A layer drawn back as it lies: its buffer's pixels are the destination's,
// moved by whole pixels, at one opacity. Most layers are this.
bool blit_layer(const DrawList& dl, const DrawCmd& c, const Dest& d, const Sc& sc)
{
    if (c.tex_pass <= 0 || c.elem_count != 6 || c.variant != Variant::None || c.stencil != StencilMode::None)
        return false;
    const Frame& f = g_frame;
    if ((size_t)c.tex_pass >= f.surf.size() || !f.surf[(size_t)c.tex_pass].drawn)
        return false;
    const Surface&  s  = f.surf[(size_t)c.tex_pass];
    const DrawPass& p  = dl.passes()[(size_t)c.tex_pass];
    const DrawIdx*  ix = dl.indices().data() + c.idx_offset;
    const DrawVert* v  = dl.vertices().data();
    const DrawVert& v0 = v[ix[0]];
    const DrawVert& v1 = v[ix[1]];
    const DrawVert& v2 = v[ix[2]];
    const DrawVert& v3 = v[ix[4]];
    const float     bw = p.box.x1 - p.box.x0, bh = p.box.y1 - p.box.y0;
    // The quad draw_back() writes: its corners in order, uv the unit square.
    if (v0.uv.x != 0.0f || v0.uv.y != 0.0f || v2.uv.x != 1.0f || v2.uv.y != 1.0f || v1.uv.x != 1.0f ||
        v1.uv.y != 0.0f || v3.uv.x != 0.0f || v3.uv.y != 1.0f)
        return false;
    if (v1.pos.y != v0.pos.y || v3.pos.x != v0.pos.x || v2.pos.x != v1.pos.x || v2.pos.y != v3.pos.y)
        return false;
    if (fabsf((v2.pos.x - v0.pos.x) - bw) > 1e-3f || fabsf((v2.pos.y - v0.pos.y) - bh) > 1e-3f)
        return false;
    const float fx = v0.pos.x - d.ox, fy = v0.pos.y - d.oy;
    const float rx = floorf(fx + 0.5f), ry = floorf(fy + 0.5f);
    if (fabsf(fx - rx) > 1e-3f || fabsf(fy - ry) > 1e-3f)
        return false;
    const int      dx = (int)rx, dy = (int)ry;
    const uint32_t tint = v0.col;
    int x0 = dx, y0 = dy, x1 = dx + s.w, y1 = dy + s.h;
    x0 = x0 < sc.x0 ? sc.x0 : x0;
    y0 = y0 < sc.y0 ? sc.y0 : y0;
    x1 = x1 > sc.x1 ? sc.x1 : x1;
    y1 = y1 > sc.y1 ? sc.y1 : y1;
    if (x1 <= x0 || y1 <= y0)
        return true;
    const int n = x1 - x0;
    if ((int)g_row.size() < n)
        g_row.resize((size_t)n);
    for (int y = y0; y < y1; ++y)
    {
        const uint32_t* src = s.px.data() + (size_t)(y - dy) * (size_t)s.w + (size_t)(x0 - dx);
        if (tint == 0xFFFFFFFFu)
            span_pixels(d, y, x0, n, src);
        else
        {
            for (int i = 0; i < n; ++i)
                g_row[(size_t)i] = mul_px(src[i], tint);
            span_pixels(d, y, x0, n, g_row.data());
        }
    }
    return true;
}

void draw_pass(const DrawList& dl, int pass, Dest d, bool inlined);

void draw_mesh(const DrawList& dl, const DrawCmd& c, const Dest& d, const Sc& sc)
{
    const std::vector<DrawVert>& vtx = dl.vertices();
    const std::vector<DrawIdx>&  idx = dl.indices();
    if ((size_t)c.idx_offset + c.elem_count > idx.size())
        return;
    if (c.tex_pass > 0)
    {
        const Frame& f = g_frame;
        if ((size_t)c.tex_pass < f.surf.size() && !f.surf[(size_t)c.tex_pass].drawn)
        {
            // No buffer for it (set_layer_budget()): its commands straight
            // into this one, where it is drawn back as it lies.
            const DrawPass& p = dl.passes()[(size_t)c.tex_pass];
            if (c.elem_count == 6 && p.tex_w <= 0)
            {
                const DrawVert& v0 = vtx[idx[c.idx_offset]];
                const DrawVert& v2 = vtx[idx[c.idx_offset + 2]];
                if (fabsf(v0.pos.x - p.box.x0) < 0.01f && fabsf(v0.pos.y - p.box.y0) < 0.01f &&
                    fabsf(v2.pos.x - p.box.x1) < 0.01f && fabsf(v2.pos.y - p.box.y1) < 0.01f)
                    draw_pass(dl, c.tex_pass, d, true);
            }
            return;
        }
        if (c.effect.kind == EffectKind::None || c.effect.kind == EffectKind::Blur ||
            c.effect.kind == EffectKind::Shadow || c.effect.kind == EffectKind::Custom)
            if (blit_layer(dl, c, d, sc))
                return;
    }
    Shader sh = shader_of(dl, c);
    // A fill samples the atlas's white texel -- the atlas, whose other texels
    // are glyphs: a triangle that reads only that texel is its colour alone.
    const bool may_fill = sh.variant == Variant::None && c.tex_pass < 0 && c.tex == draw_shared().white_tex;
    const Vec2 white    = draw_shared().white_uv;
    for (uint32_t k = c.idx_offset; k + 2 < c.idx_offset + c.elem_count; k += 3)
    {
        const DrawIdx i0 = idx[k], i1 = idx[k + 1], i2 = idx[k + 2];
        if (i0 >= vtx.size() || i1 >= vtx.size() || i2 >= vtx.size())
            continue;
        const DrawVert& a = vtx[i0];
        const DrawVert& b = vtx[i1];
        const DrawVert& e = vtx[i2];
        sh.solid = may_fill && a.uv == white && b.uv == white && e.uv == white;
        if (sh.variant == Variant::SdfText || sh.mip)
        {
            // How uv moves a pixel across and down: the triangle's own map.
            const float x1 = b.pos.x - a.pos.x, y1 = b.pos.y - a.pos.y, x2 = e.pos.x - a.pos.x, y2 = e.pos.y - a.pos.y;
            const float det = x1 * y2 - x2 * y1;
            if (det != 0.0f)
            {
                const float u1 = b.uv.x - a.uv.x, v1 = b.uv.y - a.uv.y, u2 = e.uv.x - a.uv.x, v2 = e.uv.y - a.uv.y;
                sh.ux = (u1 * y2 - u2 * y1) / det;
                sh.vx = (v1 * y2 - v2 * y1) / det;
                sh.uy = (u2 * x1 - u1 * x2) / det;
                sh.vy = (v2 * x1 - v1 * x2) / det;
            }
        }
        draw_triangle(d, sc, sh, a, b, e, c.stencil);
    }
}

//-----------------------------------------------------------------------------
// Passes, layers and effects
//-----------------------------------------------------------------------------

// The commands of `pass` into `d`. `inlined`: a layer with no buffer of its
// own, drawn where it would have been drawn back.
void draw_pass(const DrawList& dl, int pass, Dest d, bool inlined)
{
    const Frame& f = g_frame;
    if (pass < 0 || (size_t)pass >= f.of_pass.size())
        return;
    const std::vector<DrawCmd>& cmds = dl.commands();
    for (int ci : f.of_pass[(size_t)pass])
    {
        const DrawCmd& c = cmds[(size_t)ci];
        if (c.elem_count == 0)
            continue;
        Sc sc;
        if (!scissor(d, c.clip, pass == 0 || inlined, sc))
            continue;
        d.blend = c.blend;
        switch (c.kind)
        {
        case ItemKind::Rects:  draw_rects(dl, c, d, sc); break;
        case ItemKind::Quads:  draw_quads(dl, c, d, sc); break;
        case ItemKind::Shapes: draw_shapes(dl, c, d, sc); break;
        case ItemKind::Mesh:   draw_mesh(dl, c, d, sc); break;
        }
    }
}

// A Gaussian along one axis of `s`, as dil_gl.cpp's kBlurBody: sigma half the
// radius, out to three sigma.
void blur_axis(std::vector<uint32_t>& px, std::vector<uint32_t>& tmp, int w, int h, float radius, bool across)
{
    const float r = radius > 0.0f ? radius : 0.0f;
    const float sg = fmaxf(r * 0.5f, 0.5f);
    const float inv = 1.0f / (2.0f * sg * sg);
    const int   reach = (int)floorf(r * 1.5f);
    if (reach < 1)
        return;
    std::vector<float> wt((size_t)reach + 1);
    float              wsum = 1.0f;
    wt[0] = 1.0f;
    for (int i = 1; i <= reach; ++i)
    {
        wt[(size_t)i] = expf(-(float)(i * i) * inv);
        wsum += 2.0f * wt[(size_t)i];
    }
    tmp.resize(px.size());
    const int len = across ? w : h, lines = across ? h : w;
    const int step = across ? 1 : w;
    for (int l = 0; l < lines; ++l)
    {
        const uint32_t* src = px.data() + (across ? (size_t)l * (size_t)w : (size_t)l);
        uint32_t*       dst = tmp.data() + (across ? (size_t)l * (size_t)w : (size_t)l);
        for (int i = 0; i < len; ++i)
        {
            float acc[4] = {};
            for (int t = -reach; t <= reach; ++t)
            {
                int j = i + t;
                j = j < 0 ? 0 : (j >= len ? len - 1 : j);
                const uint32_t p  = src[(size_t)j * (size_t)step];
                const float    wk = wt[(size_t)(t < 0 ? -t : t)];
                acc[0] += (float)(p & 0xFFu) * wk;
                acc[1] += (float)((p >> 8) & 0xFFu) * wk;
                acc[2] += (float)((p >> 16) & 0xFFu) * wk;
                acc[3] += (float)(p >> 24) * wk;
            }
            dst[(size_t)i * (size_t)step] = (uint32_t)(acc[0] / wsum + 0.5f) | ((uint32_t)(acc[1] / wsum + 0.5f) << 8) |
                                            ((uint32_t)(acc[2] / wsum + 0.5f) << 16) |
                                            ((uint32_t)(acc[3] / wsum + 0.5f) << 24);
        }
    }
    px.swap(tmp);
}

// A blur of `radius` over a w x h buffer. A wide one is run on a smaller copy,
// as the GPU backends run theirs (dil_backend_shared.h, run_blur()): halved
// from a radius of 8, and again until the blur reaches no further than 24
// pixels of the copy, down to a sixteenth. The copy is the average of each
// block -- right, for premultiplied pixels -- and comes back filtered between
// its pixels, which a blur that wide hides.
void blur(std::vector<uint32_t>& px, std::vector<uint32_t>& tmp, int w, int h, float radius)
{
    int k = radius >= 8.0f ? 2 : 1;
    while (k < 16 && radius * 1.5f / (float)k > 24.0f)
        k *= 2;
    if (k == 1)
    {
        blur_axis(px, tmp, w, h, radius, true);
        blur_axis(px, tmp, w, h, radius, false);
        return;
    }
    const int             sw = (w + k - 1) / k, sh = (h + k - 1) / k;
    std::vector<uint32_t> small((size_t)sw * (size_t)sh);
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < sw; ++x)
        {
            uint32_t sum[4] = {}, n = 0;
            for (int yy = y * k; yy < y * k + k && yy < h; ++yy)
                for (int xx = x * k; xx < x * k + k && xx < w; ++xx)
                {
                    const uint32_t p = px[(size_t)yy * (size_t)w + (size_t)xx];
                    sum[0] += p & 0xFFu;
                    sum[1] += (p >> 8) & 0xFFu;
                    sum[2] += (p >> 16) & 0xFFu;
                    sum[3] += p >> 24;
                    ++n;
                }
            small[(size_t)y * (size_t)sw + (size_t)x] = ((sum[0] + n / 2) / n) | (((sum[1] + n / 2) / n) << 8) |
                                                        (((sum[2] + n / 2) / n) << 16) | (((sum[3] + n / 2) / n) << 24);
        }
    blur_axis(small, tmp, sw, sh, radius / (float)k, true);
    blur_axis(small, tmp, sw, sh, radius / (float)k, false);
    Image im;
    im.px  = (const uint8_t*)(const void*)small.data();
    im.w   = sw;
    im.h   = sh;
    im.bpp = 4;
    im.sw  = (float)w / (float)k;
    im.sh  = (float)h / (float)k;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            px[(size_t)y * (size_t)w + (size_t)x] =
                sample(im, ((float)x + 0.5f) / (float)w, ((float)y + 0.5f) / (float)h, false);
}

// What a layer's pixels go through before it is drawn back: a blur, or a
// shadow under it. A ShaderEffect's shader is not run.
void run_effect(Surface& s, const EffectParams& fx)
{
    if (fx.kind == EffectKind::Custom)
    {
        if (!g_said_glsl)
        {
            g_said_glsl = true;
            log_warning("dil", "the software renderer runs no ShaderEffect: its source is drawn as it is");
        }
        return;
    }
    if (fx.kind != EffectKind::Blur && fx.kind != EffectKind::Shadow)
        return;
    ++g_stats.effect_passes;
    static std::vector<uint32_t> tmp, blurred;
    if (fx.kind == EffectKind::Blur)
    {
        blur(s.px, tmp, s.w, s.h, fx.radius);
        return;
    }
    // The shadow: the blurred alpha, moved, in the shadow's colour; then the
    // layer itself over it.
    blurred = s.px;
    blur(blurred, tmp, s.w, s.h, fx.radius);
    const uint32_t ca  = fx.color >> 24;
    const uint32_t col = mul8(fx.color & 0xFFu, ca) | (mul8((fx.color >> 8) & 0xFFu, ca) << 8) |
                         (mul8((fx.color >> 16) & 0xFFu, ca) << 16) | (ca << 24);
    Image im;
    im.px  = (const uint8_t*)(const void*)blurred.data();
    im.w   = s.w;
    im.h   = s.h;
    im.bpp = 4;
    im.sw  = (float)s.w;
    im.sh  = (float)s.h;
    const float ox = fx.offset_x / (float)s.w, oy = fx.offset_y / (float)s.h;
    for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < s.w; ++x)
        {
            const float    u = ((float)x + 0.5f) / (float)s.w - ox, v = ((float)y + 0.5f) / (float)s.h - oy;
            const uint32_t a = (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) ? 0u : sample(im, u, v, false) >> 24;
            uint32_t&      o = s.px[(size_t)y * (size_t)s.w + (size_t)x];
            o = over(scale_px(col, a), o);
        }
}

void draw_layers(const DrawList& dl)
{
    Frame&                       f      = g_frame;
    const std::vector<DrawPass>& passes = dl.passes();
    const std::vector<DrawCmd>&  cmds   = dl.commands();
    for (const int level : f.levels)
    {
        if (level == 0)
            continue;
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            const DrawPass& p = passes[pi];
            if (p.depth != level)
                continue;
            Surface& s = f.surf[pi];
            const int w = p.tex_w > 0 ? p.tex_w : (int)ceilf(p.box.x1 - p.box.x0);
            const int h = p.tex_h > 0 ? p.tex_h : (int)ceilf(p.box.y1 - p.box.y0);
            if (w <= 0 || h <= 0 || w > 8192 || h > 8192)
                continue;
            const size_t need = (size_t)w * (size_t)h * 4 + (p.stencil ? (size_t)w * (size_t)h : 0);
            if (g_budget != 0 && f.bytes + need > g_budget)
            {
                if (!g_said_room)
                {
                    g_said_room = true;
                    log_warning("dil", "the software renderer: no room for a layer of %d x %d (%zu of %zu bytes "
                                       "in use); it is drawn without its effect, or not at all",
                                w, h, f.bytes, g_budget);
                }
                continue;
            }
            f.bytes += need;
            s.w = w;
            s.h = h;
            s.px.assign((size_t)w * (size_t)h, 0u);
            if (p.stencil)
                s.stencil.assign((size_t)w * (size_t)h, 0);
            s.drawn = true;
            Dest d;
            d.px      = (uint8_t*)(void*)s.px.data();
            d.stride  = w * 4;
            d.fmt     = PixelFormat::RGBA8888;
            d.w       = w;
            d.h       = h;
            d.ox      = p.box.x0;
            d.oy      = p.box.y0;
            d.stencil = p.stencil ? s.stencil.data() : nullptr;
            draw_pass(dl, (int)pi, d, false);
            ++g_stats.layers_drawn;
            if (pi < f.back_by.size() && f.back_by[pi] >= 0)
                run_effect(s, cmds[(size_t)f.back_by[pi]].effect);
            if (p.mipmap)
                build_mips((const uint8_t*)(const void*)s.px.data(), s.w, s.h, s.mips);
            else
                s.mips.clear();
        }
    }
    g_peak = f.bytes > g_peak ? f.bytes : g_peak;
}

Dest dest_of(const Target& t)
{
    Dest d;
    d.px     = (uint8_t*)t.pixels;
    d.stride = t.stride;
    d.fmt    = t.format;
    d.w      = t.width;
    d.h      = t.height;
    d.row0   = t.y0;
    d.col0   = t.x0;
    d.bpp    = bytes_per_pixel(t.format);
    return d;
}

} // namespace

//-----------------------------------------------------------------------------
// Frames
//-----------------------------------------------------------------------------

void          set_target(const Target& t) { g_target = t; }
const Target& target() { return g_target; }

void   set_layer_budget(size_t bytes) { g_budget = bytes; }
size_t layer_budget() { return g_budget; }
size_t layer_peak()
{
    const size_t p = g_peak;
    g_peak = 0;
    return p;
}

void clear(const Target& t, uint32_t color, const ClipRect* part)
{
    if (!t.pixels || t.width <= 0 || t.height <= 0)
        return;
    Dest d = dest_of(t);
    int  x0 = t.x0, y0 = t.y0, x1 = t.x0 + t.width, y1 = t.y0 + t.height;
    if (part)
    {
        const int px0 = (int)floorf(part->x0), py0 = (int)floorf(part->y0);
        const int px1 = (int)ceilf(part->x1), py1 = (int)ceilf(part->y1);
        x0 = px0 > x0 ? px0 : x0;
        y0 = py0 > y0 ? py0 : y0;
        x1 = px1 < x1 ? px1 : x1;
        y1 = py1 < y1 ? py1 : y1;
    }
    if (x1 <= x0 || y1 <= y0)
        return;
    // Written, not mixed: a clear colour's alpha is the target's own.
    const uint32_t a  = color >> 24;
    const uint32_t pm = mul8(color & 0xFFu, a) | (mul8((color >> 8) & 0xFFu, a) << 8) |
                        (mul8((color >> 16) & 0xFFu, a) << 16) | (a << 24);
    const int n = x1 - x0;
    if ((int)g_row.size() < n)
        g_row.resize((size_t)n);
    for (int i = 0; i < n; ++i)
        g_row[(size_t)i] = pm;
    for (int y = y0; y < y1; ++y)
        store_row(d, y, x0, n, g_row.data());
}

void frame_begin(const DrawList& dl, int fb_w, int fb_h)
{
    run_before_render();
    Frame& f = g_frame;
    f.dl   = &dl;
    f.fb_w = fb_w;
    f.fb_h = fb_h;
    f.open = true;
    f.bytes = 0;
    g_stats = gpu::FrameStats{};

    const std::vector<DrawPass>& passes = dl.passes();
    const std::vector<DrawCmd>&  cmds   = dl.commands();
    if (f.of_pass.size() < passes.size())
        f.of_pass.resize(passes.size());
    for (size_t i = 0; i < f.of_pass.size(); ++i)
        f.of_pass[i].clear();
    f.back_by.assign(passes.size(), -1);
    for (size_t ci = 0; ci < cmds.size(); ++ci)
    {
        const DrawCmd& c = cmds[ci];
        if (c.pass >= 0 && (size_t)c.pass < passes.size())
            f.of_pass[(size_t)c.pass].push_back((int)ci);
        if (c.tex_pass > 0 && (size_t)c.tex_pass < passes.size())
            f.back_by[(size_t)c.tex_pass] = (int)ci;
    }
    if (f.surf.size() < passes.size())
        f.surf.resize(passes.size());
    for (Surface& s : f.surf)
        s.drawn = false;
    pass_levels(passes, f.levels);
    if (passes.size() > 1)
        draw_layers(dl);
}

void draw_band(const Target& t)
{
    const Frame& f = g_frame;
    if (!f.open || !f.dl || !t.pixels || t.width <= 0 || t.height <= 0)
        return;
    const DrawShared& ds = draw_shared();
    if (ds.partial && ds.partial_clear)
        clear(t, pack4(ds.clear[0], ds.clear[1], ds.clear[2], ds.clear[3]), &ds.damage);
    draw_pass(*f.dl, 0, dest_of(t), false);
}

void frame_end()
{
    Frame& f = g_frame;
    f.open = false;
    f.dl   = nullptr;
    // The buffers themselves are kept for the next frame's layers of the same
    // size; one whose pass is gone gives its memory back.
    for (Surface& s : f.surf)
        if (!s.drawn)
        {
            std::vector<uint32_t>().swap(s.px);
            std::vector<uint8_t>().swap(s.stencil);
            std::vector<Mip>().swap(s.mips);
        }
}

void draw(const DrawList& dl, int fb_w, int fb_h, const Target& t)
{
    frame_begin(dl, fb_w, fb_h);
    draw_band(t);
    frame_end();
}

} // namespace soft

//-----------------------------------------------------------------------------
// dil::gpu, for a build that draws with this
//-----------------------------------------------------------------------------

namespace gpu {

using soft::g_generation;
using soft::g_ready;
using soft::g_tex;

bool init()
{
    if (!g_ready)
    {
        g_ready = true;
        ++g_generation;
        if (g_tex.empty())
            g_tex.resize(1);
        // A row's first pixel is its top one here, as on every backend but GL.
        draw_shared().screen_rows_up = false;
    }
    return true;
}

void shutdown()
{
    g_ready = false;
    g_tex.clear();
}

// Nothing is ever lost: the textures are this process's own memory.
void lost() {}
int  generation() { return g_generation; }
bool ready() { return g_ready; }

namespace {

// A name for a texture: one let go before, or a new one.
TextureId new_texture()
{
    for (size_t i = 1; i < g_tex.size(); ++i)
        if (g_tex[i].bpp == 0)
            return (TextureId)i;
    g_tex.emplace_back();
    return (TextureId)(g_tex.size() - 1);
}

} // namespace

TextureId create_texture(int w, int h, Format fmt, const void* pixels)
{
    if (!g_ready || w <= 0 || h <= 0)
        return 0;
    const int       bpp = fmt == Format::R8 ? 1 : 4;
    const size_t    n   = (size_t)w * (size_t)h * (size_t)bpp;
    const TextureId id  = new_texture();
    soft::Texture&  t   = g_tex[id];
    t.w    = w;
    t.h    = h;
    t.bpp  = bpp;
    t.view = nullptr;
    t.px.assign(n, 0);
    if (pixels)
        memcpy(t.px.data(), pixels, n);
    note_texture(id);
    return id;
}

void update_texture(TextureId tex, int x, int y, int w, int h, Format fmt, const void* pixels)
{
    if (tex == 0 || tex >= g_tex.size() || !pixels)
        return;
    soft::Texture& t   = g_tex[tex];
    const int      bpp = fmt == Format::R8 ? 1 : 4;
    if (t.bpp != bpp || x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > t.w || y + h > t.h)
        return;
    const uint8_t* src = (const uint8_t*)pixels;
    if (t.view)
    {
        // A view: its owner has written the pixels already, where they are.
        const uint8_t* at = t.view + ((size_t)y * (size_t)t.w + (size_t)x) * (size_t)bpp;
        if (src != at)
            for (int row = 0; row < h; ++row)
                memmove(const_cast<uint8_t*>(at) + (size_t)row * (size_t)t.w * (size_t)bpp,
                        src + (size_t)row * (size_t)w * (size_t)bpp, (size_t)w * (size_t)bpp);
        note_texture(tex);
        return;
    }
    for (int row = 0; row < h; ++row)
        memcpy(t.px.data() + ((size_t)(y + row) * (size_t)t.w + (size_t)x) * (size_t)bpp,
               src + (size_t)row * (size_t)w * (size_t)bpp, (size_t)w * (size_t)bpp);
    note_texture(tex);
}

void destroy_texture(TextureId tex)
{
    if (tex == 0 || tex >= g_tex.size())
        return;
    soft::Texture& t = g_tex[tex];
    t.w = t.h = t.bpp = 0;
    t.view            = nullptr;
    t.straight        = false;
    std::vector<uint8_t>().swap(t.px);
    std::vector<soft::Mip>().swap(t.mips);
}

// The levels under a picture, from what it holds now. Not for a glyph page
// (one byte a texel, and never drawn smaller), nor for a view.
bool make_mipmapped(TextureId tex)
{
    if (tex == 0 || tex >= g_tex.size())
        return false;
    soft::Texture& t = g_tex[tex];
    if (t.bpp != 4 || t.w <= 0 || t.h <= 0)
        return false;
    if (t.view && !t.straight)
        return false;   // a view that is written to (the glyph atlas): its levels would go stale
    if (t.straight)
    {
        // A picture in the program: the levels are made from it premultiplied,
        // and that copy is let go again.
        std::vector<uint8_t> pm((size_t)t.w * (size_t)t.h * 4);
        premultiply_rgba(t.view, (size_t)t.w * (size_t)t.h, pm.data());
        soft::build_mips(pm.data(), t.w, t.h, t.mips);
        return true;
    }
    soft::build_mips(t.px.data(), t.w, t.h, t.mips);
    return true;
}

void render(const DrawList& dl, int fb_w, int fb_h)
{
    const soft::Target& t = soft::target();
    if (!t.pixels)
    {
        run_before_render();
        return;
    }
    soft::draw(dl, fb_w, fb_h, t);
}

bool render_to_rgba(const DrawList& dl, int w, int h, std::vector<uint8_t>& rgba)
{
    if (w <= 0 || h <= 0)
        return false;
    rgba.assign((size_t)w * (size_t)h * 4, 0);
    soft::Target t;
    t.pixels = rgba.data();
    t.width  = w;
    t.height = h;
    t.stride = w * 4;
    t.format = soft::PixelFormat::RGBA8888;
    // Drawn whole, whatever part of the screen the list's own frame redraws.
    DrawShared& ds = draw_shared();
    const bool  partial = ds.partial;
    ds.partial = false;
    soft::draw(dl, w, h, t);
    ds.partial = partial;
    // Straight alpha, as a picture file holds it.
    for (size_t i = 0, n = (size_t)w * (size_t)h; i < n; ++i)
    {
        uint8_t*       p = rgba.data() + i * 4;
        const uint32_t a = p[3];
        if (a == 0u)
            p[0] = p[1] = p[2] = 0;
        else if (a != 255u)
            for (int k = 0; k < 3; ++k)
            {
                const uint32_t v = ((uint32_t)p[k] * 255u + a / 2u) / a;
                p[k] = (uint8_t)(v > 255u ? 255u : v);
            }
    }
    return true;
}

const FrameStats& last_stats() { return soft::g_stats; }

// A texture something else draws into is a texture: whoever has frames for it
// writes them with update_texture().
TextureId create_target_texture(int w, int h) { return create_texture(w, h, Format::RGBA8, nullptr); }
void*     native_device() { return nullptr; }
void*     native_texture(TextureId) { return nullptr; }
void*     command_buffer_before_frame() { return nullptr; }

} // namespace gpu

namespace soft {

TextureId create_texture_view(int w, int h, gpu::Format fmt, const void* pixels, bool straight)
{
    if (!g_ready || w <= 0 || h <= 0 || !pixels)
        return 0;
    const TextureId id = gpu::new_texture();
    Texture&        t  = g_tex[id];
    t.w    = w;
    t.h    = h;
    t.bpp  = fmt == gpu::Format::R8 ? 1 : 4;
    t.view = (const uint8_t*)pixels;
    t.straight = straight && t.bpp == 4;
    std::vector<uint8_t>().swap(t.px);
    note_texture(id);
    return id;
}

size_t texture_bytes()
{
    size_t n = 0;
    for (const Texture& t : g_tex)
        n += t.px.capacity();
    return n;
}

} // namespace soft
} // namespace dil

#endif // DIL_SOFT
