// DIL - colour glyphs. See dil_textcolor.h.
#if defined(DIL_TEXT_EMOJI) && defined(DIL_TEXT_SHAPING)

#include "dil/render/dil_textcolor.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <unordered_map>

#include "dil/render/dil_font_detail.h"
#include "dil/render/dil_textcx.h"
#include "dil/runtime/dil_png.h"

#include "hb-ot.h"
#include "hb.h"

namespace dil {
namespace font {
namespace cx {
namespace colour {

namespace {

//-----------------------------------------------------------------------------
// Geometry
//-----------------------------------------------------------------------------

struct Mat
{
    // x' = a x + c y + e; y' = b x + d y + f
    float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

    // this applied after `t`: p -> this(t(p)).
    Mat after(const Mat& t) const
    {
        Mat m;
        m.a = a * t.a + c * t.b;
        m.b = b * t.a + d * t.b;
        m.c = a * t.c + c * t.d;
        m.d = b * t.c + d * t.d;
        m.e = a * t.e + c * t.f + e;
        m.f = b * t.e + d * t.f + f;
        return m;
    }
    void apply(float x, float y, float& ox, float& oy) const
    {
        ox = a * x + c * y + e;
        oy = b * x + d * y + f;
    }
    bool invert(Mat& out) const
    {
        const float det = a * d - b * c;
        if (fabsf(det) < 1e-12f)
            return false;
        const float k = 1.0f / det;
        out.a = d * k;
        out.b = -b * k;
        out.c = -c * k;
        out.d = a * k;
        out.e = -(out.a * e + out.c * f);
        out.f = -(out.b * e + out.d * f);
        return true;
    }
};

struct Pt { float x, y; };

// An outline as it came from the font: commands over a flat list of numbers.
struct Path
{
    enum Op : uint8_t { Move, Line, Quad, Cubic, Close };
    std::vector<Op>    ops;
    std::vector<float> v;
};

void flatten(const Path& p, const Mat& m, std::vector<std::vector<Pt>>& out)
{
    std::vector<Pt> cur;
    Pt   pen{ 0, 0 };
    size_t k = 0;
    auto tx = [&](float x, float y) {
        Pt r;
        m.apply(x, y, r.x, r.y);
        return r;
    };
    auto flush = [&]() {
        if (cur.size() >= 2)
            out.push_back(cur);
        cur.clear();
    };
    for (Path::Op op : p.ops)
    {
        switch (op)
        {
        case Path::Move:
            flush();
            pen = tx(p.v[k], p.v[k + 1]);
            k += 2;
            cur.push_back(pen);
            break;
        case Path::Line:
            pen = tx(p.v[k], p.v[k + 1]);
            k += 2;
            cur.push_back(pen);
            break;
        case Path::Quad:
        {
            const Pt c = tx(p.v[k], p.v[k + 1]), t = tx(p.v[k + 2], p.v[k + 3]);
            k += 4;
            const float len = fabsf(c.x - pen.x) + fabsf(c.y - pen.y) + fabsf(t.x - c.x) + fabsf(t.y - c.y);
            const int   n   = std::max(2, std::min(24, (int)ceilf(sqrtf(len) * 1.2f)));
            for (int i = 1; i <= n; ++i)
            {
                const float s = (float)i / (float)n, u = 1 - s;
                cur.push_back({ u * u * pen.x + 2 * u * s * c.x + s * s * t.x,
                                u * u * pen.y + 2 * u * s * c.y + s * s * t.y });
            }
            pen = t;
            break;
        }
        case Path::Cubic:
        {
            const Pt c1 = tx(p.v[k], p.v[k + 1]), c2 = tx(p.v[k + 2], p.v[k + 3]), t = tx(p.v[k + 4], p.v[k + 5]);
            k += 6;
            const float len = fabsf(c1.x - pen.x) + fabsf(c1.y - pen.y) + fabsf(c2.x - c1.x) + fabsf(c2.y - c1.y) +
                              fabsf(t.x - c2.x) + fabsf(t.y - c2.y);
            const int n = std::max(2, std::min(32, (int)ceilf(sqrtf(len) * 1.2f)));
            for (int i = 1; i <= n; ++i)
            {
                const float s = (float)i / (float)n, u = 1 - s;
                cur.push_back({ u * u * u * pen.x + 3 * u * u * s * c1.x + 3 * u * s * s * c2.x + s * s * s * t.x,
                                u * u * u * pen.y + 3 * u * u * s * c1.y + 3 * u * s * s * c2.y + s * s * s * t.y });
            }
            pen = t;
            break;
        }
        case Path::Close:
            flush();
            break;
        }
    }
    flush();
}

// Coverage of a set of closed polygons in a w x h bitmap, 0..255. Signed-area
// accumulation: exact for non-overlapping contours, which is what outlines are.
void fill(const std::vector<std::vector<Pt>>& polys, int w, int h, std::vector<uint8_t>& mask)
{
    const int stride = w + 2;
    std::vector<float> acc((size_t)stride * (size_t)h, 0.0f);

    auto line = [&](Pt p0, Pt p1) {
        if (p0.y == p1.y)
            return;
        float dir = 1.0f;
        if (p0.y > p1.y)
        {
            std::swap(p0, p1);
            dir = -1.0f;
        }
        if (p1.y <= 0.0f || p0.y >= (float)h)
            return;
        const float dxdy = (p1.x - p0.x) / (p1.y - p0.y);
        float       x    = p0.x;
        if (p0.y < 0.0f)
        {
            x -= p0.y * dxdy;
            p0.y = 0.0f;
        }
        if (p1.y > (float)h)
            p1.y = (float)h;
        const int y0 = (int)floorf(p0.y), y1 = (int)ceilf(p1.y);
        for (int y = y0; y < y1 && y < h; ++y)
        {
            float* row = &acc[(size_t)y * (size_t)stride];
            const float dy = std::min((float)(y + 1), p1.y) - std::max((float)y, p0.y);
            const float xn = x + dxdy * dy;
            const float d  = dy * dir;
            float xa = std::min(x, xn), xb = std::max(x, xn);
            // Outside to the left, all of it lands in column 0; to the right, past the last.
            xa = std::max(0.0f, std::min((float)w, xa));
            xb = std::max(0.0f, std::min((float)w, xb));
            const float xaf = floorf(xa);
            const int   xai = (int)xaf;
            const float xbc = ceilf(xb);
            const int   xbi = (int)xbc;
            if (xbi <= xai + 1)
            {
                const float xmf = 0.5f * (xa + xb) - xaf;
                row[xai] += d - d * xmf;
                row[xai + 1] += d * xmf;
            }
            else
            {
                const float s   = 1.0f / (xb - xa);
                const float x0f = xa - xaf;
                const float a0  = 0.5f * s * (1.0f - x0f) * (1.0f - x0f);
                const float x1f = xb - xbc + 1.0f;
                const float am  = 0.5f * s * x1f * x1f;
                row[xai] += d * a0;
                if (xbi == xai + 2)
                {
                    row[xai + 1] += d * (1.0f - a0 - am);
                }
                else
                {
                    const float a1 = s * (1.5f - x0f);
                    row[xai + 1] += d * (a1 - a0);
                    for (int xi = xai + 2; xi < xbi - 1; ++xi)
                        row[xi] += d * s;
                    const float a2 = a1 + (float)(xbi - xai - 3) * s;
                    row[xbi - 1] += d * (1.0f - a2 - am);
                }
                row[xbi] += d * am;
            }
            x = xn;
        }
    };

    for (const auto& poly : polys)
        for (size_t i = 0; i < poly.size(); ++i)
            line(poly[i], poly[(i + 1) % poly.size()]);

    mask.assign((size_t)w * (size_t)h, 0);
    for (int y = 0; y < h; ++y)
    {
        float sum = 0.0f;
        const float* row = &acc[(size_t)y * (size_t)stride];
        for (int x = 0; x < w; ++x)
        {
            sum += row[x];
            const float c = std::min(1.0f, fabsf(sum));
            mask[(size_t)y * (size_t)w + (size_t)x] = (uint8_t)(c * 255.0f + 0.5f);
        }
    }
}

//-----------------------------------------------------------------------------
// The canvas the paint graph is drawn on
//-----------------------------------------------------------------------------

struct Layer
{
    std::vector<float> px;                 // premultiplied RGBA, w * h * 4
    hb_paint_composite_mode_t mode = HB_PAINT_COMPOSITE_MODE_SRC_OVER;
};

struct Canvas
{
    int      w = 0, h = 0;
    hb_font_t* font = nullptr;
    hb_color_t fg   = 0xFF000000u;
    unsigned   palette = 0;

    std::vector<Mat>                  xf;
    std::vector<std::vector<uint8_t>> clip;   // the product so far, one per push
    std::vector<Layer>                layers;

    Path        path_scratch;                 // push_clip_path_*

    Mat& m() { return xf.back(); }
    std::vector<float>& top() { return layers.back().px; }
    const uint8_t* clip_mask() const { return clip.empty() ? nullptr : clip.back().data(); }
};

// hb_color_t is BGRA, unpremultiplied.
struct Rgba { float r, g, b, a; };

Rgba from_hb(hb_color_t c, bool is_foreground, hb_color_t fg)
{
    Rgba o;
    if (is_foreground)
    {
        o.r = hb_color_get_red(fg) / 255.0f;
        o.g = hb_color_get_green(fg) / 255.0f;
        o.b = hb_color_get_blue(fg) / 255.0f;
        o.a = hb_color_get_alpha(fg) / 255.0f * hb_color_get_alpha(c) / 255.0f;
    }
    else
    {
        o.r = hb_color_get_red(c) / 255.0f;
        o.g = hb_color_get_green(c) / 255.0f;
        o.b = hb_color_get_blue(c) / 255.0f;
        o.a = hb_color_get_alpha(c) / 255.0f;
    }
    return o;
}

// Source-over of one premultiplied pixel `s`, scaled by `cov`, onto dst.
inline void over(float* dst, float sr, float sg, float sb, float sa, float cov)
{
    sr *= cov; sg *= cov; sb *= cov; sa *= cov;
    const float k = 1.0f - sa;
    dst[0] = sr + dst[0] * k;
    dst[1] = sg + dst[1] * k;
    dst[2] = sb + dst[2] * k;
    dst[3] = sa + dst[3] * k;
}

//-- paint callbacks ---------------------------------------------------------

Canvas& cv(void* d) { return *(Canvas*)d; }

void cb_push_transform(hb_paint_funcs_t*, void* d, float xx, float yx, float xy, float yy, float dx, float dy, void*)
{
    Canvas& c = cv(d);
    Mat t;
    t.a = xx; t.b = yx; t.c = xy; t.d = yy; t.e = dx; t.f = dy;
    c.xf.push_back(c.m().after(t));
}
void cb_pop_transform(hb_paint_funcs_t*, void* d, void*) { cv(d).xf.pop_back(); }

// Outline collection.
void d_move(hb_draw_funcs_t*, void* d, hb_draw_state_t*, float x, float y, void*)
{
    Path& p = *(Path*)d;
    p.ops.push_back(Path::Move);
    p.v.push_back(x); p.v.push_back(y);
}
void d_line(hb_draw_funcs_t*, void* d, hb_draw_state_t*, float x, float y, void*)
{
    Path& p = *(Path*)d;
    p.ops.push_back(Path::Line);
    p.v.push_back(x); p.v.push_back(y);
}
void d_quad(hb_draw_funcs_t*, void* d, hb_draw_state_t*, float cx, float cy, float x, float y, void*)
{
    Path& p = *(Path*)d;
    p.ops.push_back(Path::Quad);
    p.v.push_back(cx); p.v.push_back(cy); p.v.push_back(x); p.v.push_back(y);
}
void d_cubic(hb_draw_funcs_t*, void* d, hb_draw_state_t*, float c1x, float c1y, float c2x, float c2y, float x, float y,
             void*)
{
    Path& p = *(Path*)d;
    p.ops.push_back(Path::Cubic);
    p.v.push_back(c1x); p.v.push_back(c1y); p.v.push_back(c2x); p.v.push_back(c2y); p.v.push_back(x); p.v.push_back(y);
}
void d_close(hb_draw_funcs_t*, void* d, hb_draw_state_t*, void*)
{
    ((Path*)d)->ops.push_back(Path::Close);
}

hb_draw_funcs_t* draw_funcs()
{
    static hb_draw_funcs_t* f = [] {
        hb_draw_funcs_t* x = hb_draw_funcs_create();
        hb_draw_funcs_set_move_to_func(x, d_move, nullptr, nullptr);
        hb_draw_funcs_set_line_to_func(x, d_line, nullptr, nullptr);
        hb_draw_funcs_set_quadratic_to_func(x, d_quad, nullptr, nullptr);
        hb_draw_funcs_set_cubic_to_func(x, d_cubic, nullptr, nullptr);
        hb_draw_funcs_set_close_path_func(x, d_close, nullptr, nullptr);
        hb_draw_funcs_make_immutable(x);
        return x;
    }();
    return f;
}

// Pushes the clip a path makes, in the current transform.
void push_clip_from(Canvas& c, const Path& p)
{
    std::vector<std::vector<Pt>> polys;
    flatten(p, c.m(), polys);
    std::vector<uint8_t> mask;
    fill(polys, c.w, c.h, mask);
    if (const uint8_t* prev = c.clip_mask())
        for (size_t i = 0; i < mask.size(); ++i)
            mask[i] = (uint8_t)((mask[i] * prev[i] + 127) / 255);
    c.clip.push_back(std::move(mask));
}

void cb_push_clip_glyph(hb_paint_funcs_t*, void* d, hb_codepoint_t glyph, hb_font_t* font, void*)
{
    Canvas& c = cv(d);
    Path p;
    hb_font_draw_glyph_or_fail(font, glyph, draw_funcs(), &p);
    push_clip_from(c, p);
}

void cb_push_clip_rectangle(hb_paint_funcs_t*, void* d, float x0, float y0, float x1, float y1, void*)
{
    Canvas& c = cv(d);
    Path p;
    p.ops = { Path::Move, Path::Line, Path::Line, Path::Line, Path::Close };
    p.v   = { x0, y0, x1, y0, x1, y1, x0, y1 };
    push_clip_from(c, p);
}

hb_draw_funcs_t* cb_clip_path_start(hb_paint_funcs_t*, void* d, void** draw_data, void*)
{
    Canvas& c = cv(d);
    c.path_scratch = Path();
    *draw_data = &c.path_scratch;
    return draw_funcs();
}
void cb_clip_path_end(hb_paint_funcs_t*, void* d, void*)
{
    Canvas& c = cv(d);
    push_clip_from(c, c.path_scratch);
}
void cb_pop_clip(hb_paint_funcs_t*, void* d, void*) { cv(d).clip.pop_back(); }

// Fills the clip with whatever `colour_at(x, y)` says, source-over.
template <typename F>
void paint_region(Canvas& c, F colour_at)
{
    const uint8_t* mask = c.clip_mask();
    float* dst = c.top().data();
    for (int y = 0; y < c.h; ++y)
        for (int x = 0; x < c.w; ++x)
        {
            const size_t i = (size_t)y * (size_t)c.w + (size_t)x;
            const float  cov = mask ? mask[i] / 255.0f : 1.0f;
            if (cov <= 0.0f)
                continue;
            const Rgba s = colour_at((float)x + 0.5f, (float)y + 0.5f);
            if (s.a <= 0.0f)
                continue;
            over(dst + i * 4, s.r * s.a, s.g * s.a, s.b * s.a, s.a, cov);
        }
}

void cb_color(hb_paint_funcs_t*, void* d, hb_bool_t is_fg, hb_color_t color, void*)
{
    Canvas& c = cv(d);
    const Rgba s = from_hb(color, is_fg, c.fg);
    paint_region(c, [&](float, float) { return s; });
}

//-- gradients ---------------------------------------------------------------

struct Stops
{
    std::vector<hb_color_stop_t> s;
    hb_paint_extend_t extend = HB_PAINT_EXTEND_PAD;
    float min = 0.0f, max = 1.0f;
};

Stops read_stops(hb_color_line_t* cl)
{
    Stops st;
    unsigned count = 0;
    const unsigned total = hb_color_line_get_color_stops(cl, 0, &count, nullptr);
    st.s.resize(total);
    count = total;
    hb_color_line_get_color_stops(cl, 0, &count, st.s.data());
    st.s.resize(count);
    st.extend = hb_color_line_get_extend(cl);
    if (!st.s.empty())
        hb_paint_normalize_color_line(st.s.data(), (unsigned)st.s.size(), &st.min, &st.max);
    return st;
}

Rgba stop_colour(const Stops& st, float t, hb_color_t fg)
{
    if (st.s.empty())
        return { 0, 0, 0, 0 };
    switch (st.extend)
    {
    case HB_PAINT_EXTEND_REPEAT:
        t = t - floorf(t);
        break;
    case HB_PAINT_EXTEND_REFLECT:
    {
        t = fabsf(t);
        const float k = t - 2.0f * floorf(t * 0.5f);
        t = k > 1.0f ? 2.0f - k : k;
        break;
    }
    default:
        t = std::max(0.0f, std::min(1.0f, t));
    }
    // Premultiplied interpolation between the two stops round t.
    auto pm = [&](const hb_color_stop_t& s) {
        Rgba c = from_hb(s.color, s.is_foreground, fg);
        return Rgba{ c.r * c.a, c.g * c.a, c.b * c.a, c.a };
    };
    Rgba out;
    if (t <= st.s.front().offset)
        out = pm(st.s.front());
    else if (t >= st.s.back().offset)
        out = pm(st.s.back());
    else
    {
        size_t i = 1;
        while (i < st.s.size() && st.s[i].offset < t)
            ++i;
        const Rgba a = pm(st.s[i - 1]), b = pm(st.s[i]);
        const float span = st.s[i].offset - st.s[i - 1].offset;
        const float u = span > 0.0f ? (t - st.s[i - 1].offset) / span : 1.0f;
        out = { a.r + (b.r - a.r) * u, a.g + (b.g - a.g) * u, a.b + (b.b - a.b) * u, a.a + (b.a - a.a) * u };
    }
    if (out.a <= 0.0f)
        return { 0, 0, 0, 0 };
    return { out.r / out.a, out.g / out.a, out.b / out.a, out.a };
}

void cb_linear(hb_paint_funcs_t*, void* d, hb_color_line_t* cl, float x0, float y0, float x1, float y1, float x2,
               float y2, void*)
{
    Canvas& c = cv(d);
    const Stops st = read_stops(cl);
    Mat inv;
    if (!c.m().invert(inv))
        return;
    float ax, ay, bx, by;
    hb_paint_reduce_linear_anchors(x0, y0, x1, y1, x2, y2, &ax, &ay, &bx, &by);
    const float dx = bx - ax, dy = by - ay;
    const float px0 = ax + st.min * dx, py0 = ay + st.min * dy;
    const float ddx = (st.max - st.min) * dx, ddy = (st.max - st.min) * dy;
    const float len2 = ddx * ddx + ddy * ddy;
    paint_region(c, [&](float x, float y) {
        float lx, ly;
        inv.apply(x, y, lx, ly);
        const float t = len2 > 0.0f ? ((lx - px0) * ddx + (ly - py0) * ddy) / len2 : 0.0f;
        return stop_colour(st, t, c.fg);
    });
}

void cb_radial(hb_paint_funcs_t*, void* d, hb_color_line_t* cl, float x0, float y0, float r0, float x1, float y1,
               float r1, void*)
{
    Canvas& c = cv(d);
    const Stops st = read_stops(cl);
    Mat inv;
    if (!c.m().invert(inv))
        return;
    const float cx0 = x0 + st.min * (x1 - x0), cy0 = y0 + st.min * (y1 - y0), rr0 = r0 + st.min * (r1 - r0);
    const float cx1 = x0 + st.max * (x1 - x0), cy1 = y0 + st.max * (y1 - y0), rr1 = r0 + st.max * (r1 - r0);
    const float dcx = cx1 - cx0, dcy = cy1 - cy0, dr = rr1 - rr0;
    const float a = dcx * dcx + dcy * dcy - dr * dr;
    paint_region(c, [&](float x, float y) {
        float lx, ly;
        inv.apply(x, y, lx, ly);
        const float pdx = lx - cx0, pdy = ly - cy0;
        const float b  = pdx * dcx + pdy * dcy + rr0 * dr;
        const float cc = pdx * pdx + pdy * pdy - rr0 * rr0;
        float s = 0.0f;
        bool  ok = false;
        if (fabsf(a) < 1e-9f)
        {
            if (fabsf(b) > 1e-9f)
            {
                s  = cc / (2.0f * b);
                ok = rr0 + s * dr >= 0.0f;
            }
        }
        else
        {
            const float disc = b * b - a * cc;
            if (disc >= 0.0f)
            {
                const float sq = sqrtf(disc);
                const float s1 = (b + sq) / a, s2 = (b - sq) / a;
                const float hi = std::max(s1, s2), lo = std::min(s1, s2);
                if (rr0 + hi * dr >= 0.0f) { s = hi; ok = true; }
                else if (rr0 + lo * dr >= 0.0f) { s = lo; ok = true; }
            }
        }
        if (!ok)
            return Rgba{ 0, 0, 0, 0 };
        return stop_colour(st, s, c.fg);
    });
}

void cb_sweep(hb_paint_funcs_t*, void* d, hb_color_line_t* cl, float x0, float y0, float a0, float a1, void*)
{
    Canvas& c = cv(d);
    const Stops st = read_stops(cl);
    Mat inv;
    if (!c.m().invert(inv))
        return;
    const float s0 = a0 + st.min * (a1 - a0), s1 = a0 + st.max * (a1 - a0);
    const float span = s1 - s0;
    const float two_pi = 6.28318530718f;
    paint_region(c, [&](float x, float y) {
        float lx, ly;
        inv.apply(x, y, lx, ly);
        float ang = atan2f(ly - y0, lx - x0);
        if (ang < 0.0f)
            ang += two_pi;
        // The angle is not wrapped past 2 pi: only the part of the colour line
        // that falls in [0, 2 pi) is painted, the rest by its extend -- as
        // HarfBuzz's own hb_paint_sweep_gradient_tiles() and Skia do.
        const float t = fabsf(span) > 1e-9f ? (ang - s0) / span : 0.0f;
        return stop_colour(st, t, c.fg);
    });
}

//-- groups ------------------------------------------------------------------

void cb_push_group(hb_paint_funcs_t*, void* d, void*)
{
    Canvas& c = cv(d);
    Layer l;
    l.px.assign((size_t)c.w * (size_t)c.h * 4, 0.0f);
    c.layers.push_back(std::move(l));
}

float blend_channel(hb_paint_composite_mode_t m, float cs, float cb)
{
    switch (m)
    {
    case HB_PAINT_COMPOSITE_MODE_MULTIPLY:    return cs * cb;
    case HB_PAINT_COMPOSITE_MODE_SCREEN:      return cb + cs - cb * cs;
    case HB_PAINT_COMPOSITE_MODE_OVERLAY:     return cb <= 0.5f ? 2 * cs * cb : 1 - 2 * (1 - cs) * (1 - cb);
    case HB_PAINT_COMPOSITE_MODE_DARKEN:      return std::min(cs, cb);
    case HB_PAINT_COMPOSITE_MODE_LIGHTEN:     return std::max(cs, cb);
    case HB_PAINT_COMPOSITE_MODE_COLOR_DODGE: return cb == 0 ? 0 : (cs >= 1 ? 1 : std::min(1.0f, cb / (1 - cs)));
    case HB_PAINT_COMPOSITE_MODE_COLOR_BURN:  return cb >= 1 ? 1 : (cs <= 0 ? 0 : 1 - std::min(1.0f, (1 - cb) / cs));
    case HB_PAINT_COMPOSITE_MODE_HARD_LIGHT:  return cs <= 0.5f ? 2 * cs * cb : 1 - 2 * (1 - cs) * (1 - cb);
    case HB_PAINT_COMPOSITE_MODE_SOFT_LIGHT:
    {
        if (cs <= 0.5f)
            return cb - (1 - 2 * cs) * cb * (1 - cb);
        const float dd = cb <= 0.25f ? ((16 * cb - 12) * cb + 4) * cb : sqrtf(cb);
        return cb + (2 * cs - 1) * (dd - cb);
    }
    case HB_PAINT_COMPOSITE_MODE_DIFFERENCE:  return fabsf(cs - cb);
    case HB_PAINT_COMPOSITE_MODE_EXCLUSION:   return cb + cs - 2 * cb * cs;
    default:                                  return cs;
    }
}

void cb_pop_group(hb_paint_funcs_t*, void* d, hb_paint_composite_mode_t mode, void*)
{
    Canvas& c = cv(d);
    if (c.layers.size() < 2)
        return;
    Layer src = std::move(c.layers.back());
    c.layers.pop_back();
    float* dst = c.top().data();
    const uint8_t* mask = c.clip_mask();
    const size_t n = (size_t)c.w * (size_t)c.h;
    for (size_t i = 0; i < n; ++i)
    {
        const float cov = mask ? mask[i] / 255.0f : 1.0f;
        const float* s = &src.px[i * 4];
        float* o = &dst[i * 4];
        const float sa = s[3] * cov, da = o[3];
        const float sr = s[0] * cov, sg = s[1] * cov, sb = s[2] * cov;
        float fa = 1, fb = 1 - sa;                     // Porter-Duff factors for src and dst
        bool separable = false;
        switch (mode)
        {
        case HB_PAINT_COMPOSITE_MODE_CLEAR:     fa = 0;      fb = 0;      break;
        case HB_PAINT_COMPOSITE_MODE_SRC:       fa = 1;      fb = 0;      break;
        case HB_PAINT_COMPOSITE_MODE_DEST:      fa = 0;      fb = 1;      break;
        case HB_PAINT_COMPOSITE_MODE_SRC_OVER:  fa = 1;      fb = 1 - sa; break;
        case HB_PAINT_COMPOSITE_MODE_DEST_OVER: fa = 1 - da; fb = 1;      break;
        case HB_PAINT_COMPOSITE_MODE_SRC_IN:    fa = da;     fb = 0;      break;
        case HB_PAINT_COMPOSITE_MODE_DEST_IN:   fa = 0;      fb = sa;     break;
        case HB_PAINT_COMPOSITE_MODE_SRC_OUT:   fa = 1 - da; fb = 0;      break;
        case HB_PAINT_COMPOSITE_MODE_DEST_OUT:  fa = 0;      fb = 1 - sa; break;
        case HB_PAINT_COMPOSITE_MODE_SRC_ATOP:  fa = da;     fb = 1 - sa; break;
        case HB_PAINT_COMPOSITE_MODE_DEST_ATOP: fa = 1 - da; fb = sa;     break;
        case HB_PAINT_COMPOSITE_MODE_XOR:       fa = 1 - da; fb = 1 - sa; break;
        case HB_PAINT_COMPOSITE_MODE_PLUS:      fa = 1;      fb = 1;      break;
        case HB_PAINT_COMPOSITE_MODE_HSL_HUE:
        case HB_PAINT_COMPOSITE_MODE_HSL_SATURATION:
        case HB_PAINT_COMPOSITE_MODE_HSL_COLOR:
        case HB_PAINT_COMPOSITE_MODE_HSL_LUMINOSITY:
            fa = 1; fb = 1 - sa; break;                // not separable: drawn over
        default:
            separable = true;
        }
        if (!separable)
        {
            o[0] = std::min(1.0f, sr * fa + o[0] * fb);
            o[1] = std::min(1.0f, sg * fa + o[1] * fb);
            o[2] = std::min(1.0f, sb * fa + o[2] * fb);
            o[3] = std::min(1.0f, sa * fa + da * fb);
            continue;
        }
        // Separable blend modes, on straight colours, composed source-over.
        const float ra = sa + da - sa * da;
        const float bs[3] = { sa > 0 ? sr / sa : 0, sa > 0 ? sg / sa : 0, sa > 0 ? sb / sa : 0 };
        const float bd[3] = { da > 0 ? o[0] / da : 0, da > 0 ? o[1] / da : 0, da > 0 ? o[2] / da : 0 };
        for (int k = 0; k < 3; ++k)
        {
            const float b = blend_channel(mode, bs[k], bd[k]);
            const float mix = (1 - da) * bs[k] + da * b;
            o[k] = sa * mix + (1 - sa) * o[k];
        }
        o[3] = ra;
    }
}

hb_bool_t cb_palette(hb_paint_funcs_t*, void*, unsigned, hb_color_t*, void*) { return false; }

//-- images (CBDT, sbix) -------------------------------------------------------

// Halves an RGBA (premultiplied) image by averaging 2x2.
void halve(std::vector<float>& img, int& w, int& h)
{
    const int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
    std::vector<float> out((size_t)nw * (size_t)nh * 4, 0.0f);
    for (int y = 0; y < nh; ++y)
        for (int x = 0; x < nw; ++x)
            for (int k = 0; k < 4; ++k)
            {
                float s = 0;
                int   n = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx)
                    {
                        const int sx = std::min(w - 1, x * 2 + dx), sy = std::min(h - 1, y * 2 + dy);
                        s += img[((size_t)sy * (size_t)w + (size_t)sx) * 4 + (size_t)k];
                        ++n;
                    }
                out[((size_t)y * (size_t)nw + (size_t)x) * 4 + (size_t)k] = s / (float)n;
            }
    img.swap(out);
    w = nw;
    h = nh;
}

hb_bool_t cb_image(hb_paint_funcs_t*, void* d, hb_blob_t* blob, unsigned width, unsigned height, hb_tag_t format,
                   float, hb_glyph_extents_t* ext, void*)
{
    Canvas& c = cv(d);
    if (!ext)
        return false;
    unsigned len = 0;
    const char* data = hb_blob_get_data(blob, &len);
    if (!data || !len)
        return false;

    std::vector<float> img;   // premultiplied
    int iw = 0, ih = 0;
    if (format == HB_PAINT_IMAGE_FORMAT_PNG)
    {
        std::vector<uint8_t> px;
        std::string err;
        if (!decode_png((const uint8_t*)data, len, px, iw, ih, err))
            return false;
        img.resize((size_t)iw * (size_t)ih * 4);
        for (size_t i = 0; i < (size_t)iw * (size_t)ih; ++i)
        {
            const float a = px[i * 4 + 3] / 255.0f;
            img[i * 4 + 0] = px[i * 4 + 0] / 255.0f * a;
            img[i * 4 + 1] = px[i * 4 + 1] / 255.0f * a;
            img[i * 4 + 2] = px[i * 4 + 2] / 255.0f * a;
            img[i * 4 + 3] = a;
        }
    }
    // In 64 bits: the product in `unsigned` wrapped for sides near 32768,
    // passed against a short blob and read past it (review 2026-11-05c).
    else if (format == HB_PAINT_IMAGE_FORMAT_BGRA && width && height && width <= 4096 && height <= 4096 &&
             (uint64_t)len >= (uint64_t)width * height * 4u)
    {
        iw = (int)width;
        ih = (int)height;
        img.resize((size_t)iw * (size_t)ih * 4);
        for (size_t i = 0; i < (size_t)iw * (size_t)ih; ++i)
        {
            img[i * 4 + 0] = (uint8_t)data[i * 4 + 2] / 255.0f;
            img[i * 4 + 1] = (uint8_t)data[i * 4 + 1] / 255.0f;
            img[i * 4 + 2] = (uint8_t)data[i * 4 + 0] / 255.0f;
            img[i * 4 + 3] = (uint8_t)data[i * 4 + 3] / 255.0f;
        }
    }
    else
        return false;

    // Where it goes in local space: x_bearing, y_bearing (top, up), width, height (negative).
    const float lx0 = (float)ext->x_bearing, lx1 = lx0 + (float)ext->width;
    const float ly_top = (float)ext->y_bearing, ly_bot = ly_top + (float)ext->height;
    Mat inv;
    if (!c.m().invert(inv) || lx1 == lx0 || ly_top == ly_bot)
        return false;
    // How much smaller than the picture the destination is, to average down first.
    float sx, sy, ex, ey;
    c.m().apply(lx0, ly_top, sx, sy);
    c.m().apply(lx1, ly_bot, ex, ey);
    const float dest_w = fabsf(ex - sx), dest_h = fabsf(ey - sy);
    while (dest_w > 0 && dest_h > 0 && (float)iw > dest_w * 2.0f && (float)ih > dest_h * 2.0f && iw > 1 && ih > 1)
        halve(img, iw, ih);

    paint_region(c, [&](float x, float y) {
        float lx, ly;
        inv.apply(x, y, lx, ly);
        const float u = (lx - lx0) / (lx1 - lx0), v = (ly - ly_top) / (ly_bot - ly_top);
        if (u < 0.0f || u >= 1.0f || v < 0.0f || v >= 1.0f)
            return Rgba{ 0, 0, 0, 0 };
        const float fx = u * (float)iw - 0.5f, fy = v * (float)ih - 0.5f;
        const int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
        const float tx = fx - (float)x0, ty = fy - (float)y0;
        float acc[4] = { 0, 0, 0, 0 };
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 2; ++i)
            {
                const int px = std::max(0, std::min(iw - 1, x0 + i)), py = std::max(0, std::min(ih - 1, y0 + j));
                const float wgt = (i ? tx : 1 - tx) * (j ? ty : 1 - ty);
                for (int k = 0; k < 4; ++k)
                    acc[k] += img[((size_t)py * (size_t)iw + (size_t)px) * 4 + (size_t)k] * wgt;
            }
        if (acc[3] <= 0.0f)
            return Rgba{ 0, 0, 0, 0 };
        return Rgba{ acc[0] / acc[3], acc[1] / acc[3], acc[2] / acc[3], acc[3] };
    });
    return true;
}

hb_paint_funcs_t* paint_funcs()
{
    static hb_paint_funcs_t* f = [] {
        hb_paint_funcs_t* x = hb_paint_funcs_create();
        hb_paint_funcs_set_push_transform_func(x, cb_push_transform, nullptr, nullptr);
        hb_paint_funcs_set_pop_transform_func(x, cb_pop_transform, nullptr, nullptr);
        hb_paint_funcs_set_push_clip_glyph_func(x, cb_push_clip_glyph, nullptr, nullptr);
        hb_paint_funcs_set_push_clip_rectangle_func(x, cb_push_clip_rectangle, nullptr, nullptr);
        hb_paint_funcs_set_push_clip_path_start_func(x, cb_clip_path_start, nullptr, nullptr);
        hb_paint_funcs_set_push_clip_path_end_func(x, cb_clip_path_end, nullptr, nullptr);
        hb_paint_funcs_set_pop_clip_func(x, cb_pop_clip, nullptr, nullptr);
        hb_paint_funcs_set_color_func(x, cb_color, nullptr, nullptr);
        hb_paint_funcs_set_image_func(x, cb_image, nullptr, nullptr);
        hb_paint_funcs_set_linear_gradient_func(x, cb_linear, nullptr, nullptr);
        hb_paint_funcs_set_radial_gradient_func(x, cb_radial, nullptr, nullptr);
        hb_paint_funcs_set_sweep_gradient_func(x, cb_sweep, nullptr, nullptr);
        hb_paint_funcs_set_push_group_func(x, cb_push_group, nullptr, nullptr);
        hb_paint_funcs_set_pop_group_func(x, cb_pop_group, nullptr, nullptr);
        hb_paint_funcs_set_custom_palette_color_func(x, cb_palette, nullptr, nullptr);
        hb_paint_funcs_make_immutable(x);
        return x;
    }();
    return f;
}

} // namespace

bool is_colour_face(Face* f)
{
    static std::unordered_map<uint32_t, bool> cache;
    const uint32_t id = detail::face_id(f);
    auto it = cache.find(id);
    if (it != cache.end())
        return it->second;
    bool yes = false;
    if (hb_font_t* font = (hb_font_t*)hb_font_of(f))
    {
        hb_face_t* face = hb_font_get_face(font);
        yes = hb_ot_color_has_layers(face) || hb_ot_color_has_paint(face) || hb_ot_color_has_png(face);
    }
    cache.emplace(id, yes);
    return yes;
}

bool render(Face* f, int gid, float px, Bitmap& out)
{
    hb_font_t* font = (hb_font_t*)hb_font_of(f);
    if (!font || gid <= 0)
        return false;

    const float k       = detail::unit_scale(f, px);     // px per font unit
    const int   upem    = detail::units_per_em(f);
    const float adv     = std::max(detail::glyph_advance_px(f, gid, px), (float)upem * k * 0.5f);
    // The box the glyph is painted into: its advance wide, from the descent to the
    // ascent, with a pixel to spare on every side.
    const float asc = std::max(font::ascent(f, px), 1.0f);
    const float desc = font::descent(f, px);              // negative
    const float pad = 1.0f;
    const float left = -pad;
    const float top_up = asc + pad;
    const int W = std::max(1, (int)ceilf(adv + 2 * pad));
    const int H = std::max(1, (int)ceilf(asc - desc + 2 * pad));
    if (W > 512 || H > 512)
        return false;

    Canvas c;
    c.w = W;
    c.h = H;
    c.font = font;
    Mat base;
    base.a = k;
    base.d = -k;
    base.e = -left;
    base.f = top_up;
    c.xf.push_back(base);
    Layer l0;
    l0.px.assign((size_t)W * (size_t)H * 4, 0.0f);
    c.layers.push_back(std::move(l0));

    if (!hb_font_paint_glyph_or_fail(font, (hb_codepoint_t)gid, paint_funcs(), &c, 0, 0xFF000000u))
        return false;

    out.w = W;
    out.h = H;
    out.left = left;
    out.top  = -top_up;
    out.rgba.assign((size_t)W * (size_t)H * 4, 0);
    const std::vector<float>& px0 = c.layers.front().px;
    bool any = false;
    for (size_t i = 0; i < (size_t)W * (size_t)H; ++i)
    {
        const float a = px0[i * 4 + 3];
        if (a <= 0.0f)
            continue;
        any = true;
        for (int q = 0; q < 3; ++q)
            out.rgba[i * 4 + (size_t)q] = (uint8_t)std::min(255.0f, px0[i * 4 + (size_t)q] / a * 255.0f + 0.5f);
        out.rgba[i * 4 + 3] = (uint8_t)std::min(255.0f, a * 255.0f + 0.5f);
    }
    return any;
}

} // namespace colour
} // namespace cx
} // namespace font
} // namespace dil

#endif // DIL_TEXT_EMOJI && DIL_TEXT_SHAPING
