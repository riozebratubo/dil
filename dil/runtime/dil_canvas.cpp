// Canvas -- see dil_canvas.h.
//
// Its own translation unit, reached only by an app with a Canvas element, so
// every other app keeps none of it after --gc-sections.

#include "dil/runtime/dil_canvas.h"
#include "dil/runtime/dil_ascii.h"

#include "dil/render/dil_box_shadow.h"
#include "dil/render/dil_font.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_color.h"
#include "dil/runtime/dil_encode.h"

#include <math.h>
#include <cmath>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace dil {

//-----------------------------------------------------------------------------
// The list
//-----------------------------------------------------------------------------

// One thing a context drew, with everything it was drawn under.
struct Canvas::Op
{
    enum class Kind : uint8_t { Fill, Stroke, Clear, Image, Text, Put };
    Kind kind = Kind::Fill;

    Mat2D       xf;                  // user space -> canvas dp, when it was drawn
    float       alpha = 1.0f;
    BlendMode   blend = BlendMode::Normal;
    int         clip  = -1;
    CanvasStyle style;

    // Fill and Stroke: the path, already in canvas dp.
    PainterPath path;
    FillRule    rule = FillRule::Winding;
    float       width = 1.0f;        // user units
    Cap         cap   = Cap::Flat;
    Join        join  = Join::Miter;
    float       miter = 10.0f;
    bool        svg_miter = false;   // lineJoin written "miter": SVG's miter
    std::vector<float> dash;
    float       dash_offset = 0.0f;

    // The shadow.
    Color shadow = Color::rgba(0, 0, 0, 0);
    float shadow_blur = 0.0f, shadow_x = 0.0f, shadow_y = 0.0f;

    // Fill: the path is this rectangle alone, in canvas dp, its corners all
    // `box_r` round (Canvas::BoxHint): its shadow needs no layer.
    bool  box = false;
    Vec2  box_a, box_b;
    float box_r = 0.0f;

    // Image: by URL, an Image element, or pixels. Clear and Put: the rect.
    std::string src;
    Image*      image = nullptr;
    float       sx = 0, sy = 0, sw = -1, sh = -1, dx = 0, dy = 0, dw = -1, dh = -1;
    struct Pixels
    {
        int                  w = 0, h = 0;
        std::vector<uint8_t> rgba;
        TextureId            tex = 0;
        int                  gen = -1;
        ~Pixels()
        {
            if (tex && gen == gpu::generation())
                gpu::destroy_texture(tex);
        }
    };
    std::shared_ptr<Pixels> pixels;

    // Text.
    std::string text;
    std::string family;
    float       font_px = 10.0f;
    int         weight  = 400;
    bool        italic  = false;
    std::string align, baseline;
    float       max_width = -1.0f;

    // The triangles, made the first time and kept while they still hold.
    DrawRecording mesh;
    bool          cached = false;
    bool          uncacheable = false;
    float         key_s = 0.0f;
    uint32_t      key_font = 0;
    uint32_t      key_atlas = 0;   // font::atlas_epoch(): a wiped page names other glyphs
    int           key_gfx = -1;

    // Stroke: whether the line may lie on itself (stroke_overlaps()) and the
    // box it is drawn in -- from the canvas's corner, since the op outlives a
    // move of the Canvas as its mesh does -- worked out once for the scale
    // `once_s`.
    float    once_s = -1.0f;
    bool     once   = false;
    ClipRect once_box{};
};

// A clip() path, intersected with the clip in force when it was set.
struct Canvas::Clip
{
    PainterPath path;
    FillRule    rule   = FillRule::Winding;
    int         parent = -1;
};

// A picture named by URL.
struct Canvas::Picture
{
    std::string            url;
    std::unique_ptr<Image> image;
    bool                   announced = false;
};

namespace {

// Frame thread only: the Canvas whose onPaint is running.
Canvas* g_painting = nullptr;

// How much a transform scales lengths, on average.
float xf_scale(const Mat2D& m)
{
    const float d = m.a * m.d - m.b * m.c;
    return sqrtf(d < 0.0f ? -d : d);
}

bool invert2d(const Mat2D& m, Mat2D& out)
{
    const float d = m.a * m.d - m.b * m.c;
    if (fabsf(d) < 1e-12f)
        return false;
    const float k = 1.0f / d;
    out.a  = m.d * k;
    out.b  = -m.b * k;
    out.c  = -m.c * k;
    out.d  = m.a * k;
    out.tx = (m.c * m.ty - m.d * m.tx) * k;
    out.ty = (m.b * m.tx - m.a * m.ty) * k;
    return true;
}

// Context2D's colour spellings: rgb(), rgba(), hsl(), hsla(), and what
// the parser reads (names, #rgb, #rrggbb, #aarrggbb).
bool parse_css_color(const std::string& s0, Color& out)
{
    std::string s;
    for (char ch : s0)
        if (ch != ' ' && ch != '\t')
            s += (char)dil::ascii::lower((unsigned char)ch);
    auto fn = [&](const char* name, float v[4], int& n) {
        const size_t l = strlen(name);
        if (s.compare(0, l, name) != 0 || s.size() < l + 2 || s[l] != '(' || s.back() != ')')
            return false;
        n = 0;
        const char* p = s.c_str() + l + 1;
        while (*p && *p != ')' && n < 4)
        {
            char* end = nullptr;
            v[n] = strtof(p, &end);
            // strtof reads "nan", "inf" and an exponent past a float as numbers,
            // which CSS does not: not a colour, so the style stays as it was (a
            // NaN went on to (uint8_t)NaN, which is undefined).
            if (end == p || !std::isfinite(v[n]))
                return false;
            p = end;
            if (*p == '%')
            {
                v[n] = v[n] / 100.0f * (n == 3 ? 1.0f : 255.0f);
                ++p;
            }
            ++n;
            if (*p == ',')
                ++p;
        }
        return n >= 3;
    };
    float v[4] = { 0, 0, 0, 1 };
    int   n    = 0;
    if (fn("rgba", v, n) || fn("rgb", v, n))
    {
        const float a = n > 3 ? v[3] : 1.0f;
        out = Color::rgba((uint8_t)clampf(v[0], 0, 255), (uint8_t)clampf(v[1], 0, 255),
                          (uint8_t)clampf(v[2], 0, 255), (uint8_t)(clampf(a, 0, 1) * 255.0f + 0.5f));
        return true;
    }
    if (fn("hsla", v, n) || fn("hsl", v, n))
    {
        // The percentages came out on 0..255; hue in degrees.
        const float h = fmodf(fmodf(v[0], 360.0f) + 360.0f, 360.0f) / 60.0f;
        const float sat = clampf(v[1] / 255.0f, 0, 1), lig = clampf(v[2] / 255.0f, 0, 1);
        const float ch = (1.0f - fabsf(2.0f * lig - 1.0f)) * sat;
        const float x  = ch * (1.0f - fabsf(fmodf(h, 2.0f) - 1.0f));
        float r = 0, g = 0, b = 0;
        if (h < 1)      { r = ch; g = x; }
        else if (h < 2) { r = x; g = ch; }
        else if (h < 3) { g = ch; b = x; }
        else if (h < 4) { g = x; b = ch; }
        else if (h < 5) { r = x; b = ch; }
        else            { r = ch; b = x; }
        const float m = lig - ch * 0.5f;
        const float a = n > 3 ? v[3] : 1.0f;
        out = Color::rgba((uint8_t)((r + m) * 255.0f + 0.5f), (uint8_t)((g + m) * 255.0f + 0.5f),
                          (uint8_t)((b + m) * 255.0f + 0.5f), (uint8_t)(clampf(a, 0, 1) * 255.0f + 0.5f));
        return true;
    }
    return color_from_string(s0, out, HexOrder::ArgbFirst);
}

// A CSS font: "[italic] [bold|<weight>] <size>px|pt <family>", as Context2D's
// `font` is written ("10px sans-serif", "bold 16px Roboto").
void parse_font(const std::string& f, std::string& family, float& px, int& weight, bool& italic)
{
    family = "";
    px     = 10.0f;
    weight = 400;
    italic = false;
    size_t i = 0;
    while (i < f.size())
    {
        while (i < f.size() && f[i] == ' ')
            ++i;
        size_t j = i;
        while (j < f.size() && f[j] != ' ')
            ++j;
        const std::string w = f.substr(i, j - i);
        if (w.empty())
            break;
        if (w == "italic" || w == "oblique")
            italic = true;
        else if (w == "bold" || w == "bolder")
            weight = 700;
        else if (w == "normal" || w == "lighter")
            ;
        else if (isdigit((unsigned char)w[0]) && w.size() == 3 && w.find_first_not_of("0123456789") == std::string::npos)
            weight = atoi(w.c_str());
        else if (isdigit((unsigned char)w[0]) || w[0] == '.')
        {
            px = strtof(w.c_str(), nullptr);
            if (w.find("pt") != std::string::npos)
                px *= 4.0f / 3.0f;
            // The rest is the family, quotes and all.
            family = j < f.size() ? f.substr(j + 1) : std::string();
            // The first of a list, then its spaces and quotes off: trimmed before the cut,
            // `"Roboto Slab", serif` kept its closing quote (until 2026-12-08, found
            // porting Canvas to rdil).
            const size_t comma = family.find(',');
            if (comma != std::string::npos)
                family = family.substr(0, comma);
            while (!family.empty() && (family[0] == ' ' || family[0] == '"' || family[0] == '\''))
                family.erase(0, 1);
            while (!family.empty() && (family.back() == ' ' || family.back() == '"' || family.back() == '\''))
                family.pop_back();
            if (family == "sans-serif" || family == "serif" || family == "monospace")
                family = "";
            return;
        }
        i = j;
    }
}

BlendMode composite_mode(const std::string& op)
{
    std::string o = op;
    struct M { const char* n; BlendMode m; };
    static const M kModes[] = {
        { "source-over", BlendMode::Normal },          { "source-in", BlendMode::SourceIn },
        { "source-out", BlendMode::SourceOut },        { "source-atop", BlendMode::SourceAtop },
        { "destination-over", BlendMode::DestinationOver }, { "destination-in", BlendMode::DestinationIn },
        { "destination-out", BlendMode::DestinationOut }, { "destination-atop", BlendMode::DestinationAtop },
        { "xor", BlendMode::Xor },                     { "copy", BlendMode::Copy },
        { "clear", BlendMode::Clear },                 { "destination", BlendMode::Destination },
        { "lighter", BlendMode::Add },                 { "plus", BlendMode::Add },
        { "multiply", BlendMode::Multiply },           { "screen", BlendMode::Screen },
        { "overlay", BlendMode::Overlay },             { "darken", BlendMode::Darken },
        { "lighten", BlendMode::Lighten },             { "color-dodge", BlendMode::ColorDodge },
        { "color-burn", BlendMode::ColorBurn },        { "hard-light", BlendMode::HardLight },
        { "soft-light", BlendMode::SoftLight },        { "difference", BlendMode::Difference },
        { "exclusion", BlendMode::Exclusion },         { "hue", BlendMode::Hue },
        { "saturation", BlendMode::Saturation },       { "color", BlendMode::Color },
        { "luminosity", BlendMode::Luminosity },
    };
    for (const M& m : kModes)
        if (o == m.n)
        {
            // One that reads what is under it is drawn through the blend
            // shader, which nothing else registers for a Canvas (dilc does
            // only for a layer.blendMode written in a screen).
            if (blend_needs_shader(m.m))
                use_blend_shader();
            return m.m;
        }
    return BlendMode::Normal;
}

Cap cap_of(const std::string& s) { return s == "round" ? Cap::Round : s == "square" ? Cap::Square : Cap::Flat; }
Join join_of(const std::string& s) { return s == "round" ? Join::Round : s == "bevel" ? Join::Bevel : Join::Miter; }

// A path in canvas dp into a flattened one, through `m` (canvas dp -> where it
// is drawn), at a tolerance for that scale.
void build_path(const PainterPath& pp, const Mat2D& m, Path& out)
{
    out.clear();
    for (const PainterPath::Step& st : pp.steps())
    {
        const float* v = st.v;
        switch (st.op)
        {
        case PainterPath::Op::Move:  out.move_to(m.map(Vec2(v[0], v[1]))); break;
        case PainterPath::Op::Line:  out.line_to(m.map(Vec2(v[0], v[1]))); break;
        case PainterPath::Op::Quad:  out.quad_to(m.map(Vec2(v[0], v[1])), m.map(Vec2(v[2], v[3]))); break;
        case PainterPath::Op::Cubic:
            out.cubic_to(m.map(Vec2(v[0], v[1])), m.map(Vec2(v[2], v[3])), m.map(Vec2(v[4], v[5])));
            break;
        case PainterPath::Op::Close: out.close(); break;
        case PainterPath::Op::Ellipse: break;   // never written here
        }
    }
}

// The texture and pixel size of a picture an op names; 0 when it is not ready.
TextureId picture_texture(Canvas& cv, const Canvas::Op& op, const Ctx& c, float& w, float& h);

// An ImageData's size from the script's numbers: true when it is one that can
// be held -- each side no more than a texture has (getImageData draws into
// one), 16M pixels all told (an int a channel: 256 MB). Context2D throws for
// a size it cannot make; here a size gone wrong -- NaN, a sum that ran away --
// made an int of it (undefined past INT_MAX) and asked for gigabytes, which
// is an abort with exceptions off. Such a one is empty instead.
constexpr int    kMaxImageSide   = 16384;
constexpr size_t kMaxImagePixels = (size_t)16 << 20;

bool image_data_size(float w, float h, int& iw, int& ih)
{
    iw = ih = 0;
    if (!(w >= 0.0f && w <= (float)kMaxImageSide && h >= 0.0f && h <= (float)kMaxImageSide))
    {
        static bool said = false;
        if (!said && (w == w && h == h))
            fprintf(stderr, "dil: Canvas image data of %g x %g is too large to hold\n", (double)w, (double)h);
        said = true;
        return false;
    }
    iw = (int)w;
    ih = (int)h;
    if ((size_t)iw * (size_t)ih > kMaxImagePixels)
    {
        static bool said = false;
        if (!said)
            fprintf(stderr, "dil: Canvas image data of %d x %d is too large to hold\n", iw, ih);
        said = true;
        iw = ih = 0;
        return false;
    }
    return true;
}

} // namespace

//-----------------------------------------------------------------------------
// Styles and gradients
//-----------------------------------------------------------------------------

void CanvasGradient::addColorStop(float offset, Color c)
{
    if (!d)
        return;
    GradientStop s;
    s.at  = clampf(offset, 0.0f, 1.0f);
    s.col = c.u32();
    // Sorted by offset; equal offsets keep the order they came in (a hard edge).
    auto at = std::upper_bound(d->stops.begin(), d->stops.end(), s,
                               [](const GradientStop& a, const GradientStop& b) { return a.at < b.at; });
    d->stops.insert(at, s);
}

void CanvasGradient::addColorStop(float offset, const std::string& c)
{
    Color col = Color::rgba(0, 0, 0, 0);
    parse_css_color(c, col);
    addColorStop(offset, col);
}

CanvasStyle& CanvasStyle::operator=(Color c)
{
    kind  = Kind::Color;
    color = c;
    return *this;
}

CanvasStyle& CanvasStyle::operator=(const std::string& s)
{
    Color c = color;
    if (parse_css_color(s, c))
    {
        kind  = Kind::Color;
        color = c;
    }
    return *this;
}

CanvasStyle& CanvasStyle::operator=(const CanvasGradient& g)
{
    kind     = Kind::Gradient;
    gradient = g;
    return *this;
}

CanvasStyle& CanvasStyle::operator=(const CanvasPattern& p)
{
    kind    = Kind::Pattern;
    pattern = p;
    return *this;
}

void CanvasStyle::addColorStop(float offset, Color c)
{
    if (kind == Kind::Gradient)
        gradient.addColorStop(offset, c);
}

void CanvasStyle::addColorStop(float offset, const std::string& c)
{
    if (kind == Kind::Gradient)
        gradient.addColorStop(offset, c);
}

//-----------------------------------------------------------------------------
// The context
//-----------------------------------------------------------------------------

CanvasContext canvas_get_context(const std::string& /*kind*/)
{
    CanvasContext ctx;
    ctx.canvas_ = g_painting;
    ctx.pull();
    return ctx;
}

void CanvasContext::push()
{
    if (canvas_)
        canvas_->state_ = *static_cast<const CanvasState*>(this);
}

void CanvasContext::pull()
{
    if (canvas_)
        *static_cast<CanvasState*>(this) = canvas_->state_;
}

// What every call starts with: the fields to the Canvas. `cv` is null when the
// context belongs to none.
#define DIL_CANVAS_BEGIN         \
    if (!canvas_)                \
        return;                  \
    push();                      \
    Canvas& cv = *canvas_;       \
    (void)cv

void CanvasContext::beginPath()
{
    DIL_CANVAS_BEGIN;
    cv.path_.clear();
    cv.box_hint_.steps = 0;
}

void CanvasContext::closePath()
{
    DIL_CANVAS_BEGIN;
    cv.path_.closeSubpath();
}

void CanvasContext::moveTo(float x, float y)
{
    DIL_CANVAS_BEGIN;
    const Vec2 p = xf.map(Vec2(x, y));
    cv.path_.moveTo(p.x, p.y);
}

void CanvasContext::lineTo(float x, float y)
{
    DIL_CANVAS_BEGIN;
    const Vec2 p = xf.map(Vec2(x, y));
    // Context2D: a lineTo with no current point is a moveTo.
    if (cv.path_.isEmpty())
        cv.path_.moveTo(p.x, p.y);
    else
        cv.path_.lineTo(p.x, p.y);
}

void CanvasContext::quadraticCurveTo(float cx, float cy, float x, float y)
{
    DIL_CANVAS_BEGIN;
    const Vec2 c = xf.map(Vec2(cx, cy)), p = xf.map(Vec2(x, y));
    if (cv.path_.isEmpty())
        cv.path_.moveTo(c.x, c.y);
    cv.path_.quadTo(c.x, c.y, p.x, p.y);
}

void CanvasContext::bezierCurveTo(float x1, float y1, float x2, float y2, float x, float y)
{
    DIL_CANVAS_BEGIN;
    const Vec2 a = xf.map(Vec2(x1, y1)), b = xf.map(Vec2(x2, y2)), p = xf.map(Vec2(x, y));
    if (cv.path_.isEmpty())
        cv.path_.moveTo(a.x, a.y);
    cv.path_.cubicTo(a.x, a.y, b.x, b.y, p.x, p.y);
}

namespace {

// An arc of the ellipse at (cx, cy) with radii rx, ry, from a0 to a1 radians
// (clockwise on screen as they grow), as cubics of at most a quarter turn each,
// through `m` into `path`; joined to what is there by a line, or started.
void add_arc(PainterPath& path, const Mat2D& m, float cx, float cy, float rx, float ry, float a0, float a1)
{
    const float sweep = a1 - a0;
    const float turns = ceilf(fabsf(sweep) / (3.14159265f * 0.5f) - 1e-4f);
    const int   segs  = turns >= 1.0f ? (turns < 8.0f ? (int)turns : 8) : 1;   // a sweep is a turn at most; NaN is one
    const float step  = sweep / (float)segs;
    const float k     = 4.0f / 3.0f * tanf(step / 4.0f);
    auto pt = [&](float a) { return m.map(Vec2(cx + rx * cosf(a), cy + ry * sinf(a))); };
    const Vec2 p0 = pt(a0);
    if (path.isEmpty())
        path.moveTo(p0.x, p0.y);
    else
        path.lineTo(p0.x, p0.y);
    float a = a0;
    for (int i = 0; i < segs; ++i)
    {
        const float b  = a + step;
        const Vec2  c1 = m.map(Vec2(cx + rx * (cosf(a) - k * sinf(a)), cy + ry * (sinf(a) + k * cosf(a))));
        const Vec2  c2 = m.map(Vec2(cx + rx * (cosf(b) + k * sinf(b)), cy + ry * (sinf(b) - k * cosf(b))));
        const Vec2  e  = pt(b);
        path.cubicTo(c1.x, c1.y, c2.x, c2.y, e.x, e.y);
        a = b;
    }
}

} // namespace

void CanvasContext::arc(float x, float y, float r, float a0, float a1, bool anticlockwise)
{
    DIL_CANVAS_BEGIN;
    if (r < 0.0f)
        return;
    // As the HTML canvas sweeps: clockwise from a0 to a1, or the other way,
    // a full turn at most.
    const float tau = 6.28318531f;
    float sweep = a1 - a0;
    if (!anticlockwise)
    {
        if (sweep >= tau)
            sweep = tau;
        else
        {
            sweep = fmodf(sweep, tau);
            if (sweep < 0.0f)
                sweep += tau;
        }
    }
    else
    {
        if (sweep <= -tau)
            sweep = -tau;
        else
        {
            sweep = fmodf(sweep, tau);
            if (sweep > 0.0f)
                sweep -= tau;
        }
    }
    add_arc(cv.path_, xf, x, y, r, r, a0, a0 + sweep);
}

void CanvasContext::arcTo(float x1, float y1, float x2, float y2, float r)
{
    DIL_CANVAS_BEGIN;
    // The current point back in user space.
    Mat2D inv;
    if (cv.path_.isEmpty() || !invert2d(xf, inv))
    {
        moveTo(x1, y1);
        return;
    }
    const Vec2 p0 = inv.map(cv.path_.currentPosition());
    const Vec2 d0(p0.x - x1, p0.y - y1), d2(x2 - x1, y2 - y1);
    const float l0 = sqrtf(d0.x * d0.x + d0.y * d0.y), l2 = sqrtf(d2.x * d2.x + d2.y * d2.y);
    const float cross = d0.x * d2.y - d0.y * d2.x;
    if (r <= 0.0f || l0 < 1e-6f || l2 < 1e-6f || fabsf(cross) < 1e-6f)
    {
        lineTo(x1, y1);
        return;
    }
    const float cosv  = (d0.x * d2.x + d0.y * d2.y) / (l0 * l2);
    const float angle = acosf(clampf(cosv, -1.0f, 1.0f));
    const float t     = r / tanf(angle * 0.5f);
    const Vec2  t0(x1 + d0.x / l0 * t, y1 + d0.y / l0 * t);
    const Vec2  t2(x1 + d2.x / l2 * t, y1 + d2.y / l2 * t);
    // The centre: along the bisector, r / sin(angle / 2) from the corner.
    const Vec2  bis(d0.x / l0 + d2.x / l2, d0.y / l0 + d2.y / l2);
    const float bl = sqrtf(bis.x * bis.x + bis.y * bis.y);
    const float h  = r / sinf(angle * 0.5f);
    const Vec2  c(x1 + bis.x / bl * h, y1 + bis.y / bl * h);
    const float a0 = atan2f(t0.y - c.y, t0.x - c.x);
    float       a1 = atan2f(t2.y - c.y, t2.x - c.x);
    // The short way round.
    float sweep = a1 - a0;
    while (sweep > 3.14159265f)
        sweep -= 6.28318531f;
    while (sweep < -3.14159265f)
        sweep += 6.28318531f;
    add_arc(cv.path_, xf, c.x, c.y, r, r, a0, a0 + sweep);
}

namespace {

// The rectangle x, y, w, h with corners `r` round, under `xf`, into `out` in
// canvas dp -- when `xf` neither turns nor stretches it, so it is still one --
// holding while the path has `steps` steps. Otherwise `out` holds nothing.
bool box_hint(Canvas::BoxHint& out, const Mat2D& xf, float x, float y, float w, float h, float r, size_t steps)
{
    out.steps = 0;
    const float k = fabsf(xf.a);
    if (xf.b != 0.0f || xf.c != 0.0f || k <= 0.0f || fabsf(k - fabsf(xf.d)) > k * 1e-5f)
        return false;
    const Vec2 p = xf.map(Vec2(x, y)), q = xf.map(Vec2(x + w, y + h));
    out.a = Vec2(fminf(p.x, q.x), fminf(p.y, q.y));
    out.b = Vec2(fmaxf(p.x, q.x), fmaxf(p.y, q.y));
    out.r = r * k;
    if (out.b.x <= out.a.x || out.b.y <= out.a.y)
        return false;
    out.steps = steps;
    return true;
}

} // namespace

void CanvasContext::rect(float x, float y, float w, float h)
{
    DIL_CANVAS_BEGIN;
    const bool first = cv.path_.isEmpty();
    const Vec2 a = xf.map(Vec2(x, y)), b = xf.map(Vec2(x + w, y)), c = xf.map(Vec2(x + w, y + h)),
               d = xf.map(Vec2(x, y + h));
    cv.path_.moveTo(a.x, a.y);
    cv.path_.lineTo(b.x, b.y);
    cv.path_.lineTo(c.x, c.y);
    cv.path_.lineTo(d.x, d.y);
    cv.path_.closeSubpath();
    if (first)
        box_hint(cv.box_hint_, xf, x, y, w, h, 0.0f, cv.path_.steps().size());
    else
        cv.box_hint_.steps = 0;
}

void CanvasContext::roundedRect(float x, float y, float w, float h, float xr, float yr)
{
    DIL_CANVAS_BEGIN;
    xr = clampf(xr, 0.0f, fabsf(w) * 0.5f);
    yr = clampf(yr, 0.0f, fabsf(h) * 0.5f);
    if (xr <= 0.0f || yr <= 0.0f)
    {
        rect(x, y, w, h);
        return;
    }
    const float pi = 3.14159265f;
    PainterPath& p = cv.path_;
    const bool   first = p.isEmpty();
    // From the left side, where the top left corner begins, as
    // a rounded rectangle goes round: it is where the path is left
    // (what a lineTo or an arc after it starts from) and where a dash
    // pattern begins. It began on the top edge, a corner further on.
    const Vec2 s = xf.map(Vec2(x, y + yr));
    p.moveTo(s.x, s.y);
    add_arc(p, xf, x + xr, y + yr, xr, yr, pi, pi * 1.5f);
    add_arc(p, xf, x + w - xr, y + yr, xr, yr, -pi * 0.5f, 0.0f);
    add_arc(p, xf, x + w - xr, y + h - yr, xr, yr, 0.0f, pi * 0.5f);
    add_arc(p, xf, x + xr, y + h - yr, xr, yr, pi * 0.5f, pi);
    p.closeSubpath();
    if (first && xr == yr)
        box_hint(cv.box_hint_, xf, x, y, w, h, xr, p.steps().size());
    else
        cv.box_hint_.steps = 0;
}

void CanvasContext::ellipse(float x, float y, float w, float h)
{
    DIL_CANVAS_BEGIN;
    // The ellipse inside the rectangle, a contour of its own.
    PainterPath& p  = cv.path_;
    const float  rx = w * 0.5f, ry = h * 0.5f;
    const Vec2   s  = xf.map(Vec2(x + w, y + ry));
    p.moveTo(s.x, s.y);
    add_arc(p, xf, x + rx, y + ry, rx, ry, 0.0f, 6.28318531f);
    p.closeSubpath();
}

void CanvasContext::text(const std::string& s, float x, float y)
{
    DIL_CANVAS_BEGIN;
    std::string fam;
    float       px = 10.0f;
    int         wt = 400;
    bool        it = false;
    parse_font(font, fam, px, wt, it);
    Path glyphs;
    glyphs.set_tolerance(0.05f);
    // Context2D's text() puts the baseline at y.
    add_text_outline(glyphs, fam.c_str(), px, wt, it, s.c_str(), Vec2(x, y), true);
    for (int i = 0; i < glyphs.contour_count(); ++i)
    {
        const Vec2* pts = glyphs.contour(i);
        const int   n   = glyphs.contour_size(i);
        for (int k = 0; k < n; ++k)
        {
            const Vec2 q = xf.map(pts[k]);
            if (k == 0)
                cv.path_.moveTo(q.x, q.y);
            else
                cv.path_.lineTo(q.x, q.y);
        }
        cv.path_.closeSubpath();
    }
}

namespace {

// The op every drawing call starts from: the state it is drawn under.
Canvas::Op op_from(const CanvasState& st)
{
    Canvas::Op op;
    op.xf          = st.xf;
    op.alpha       = clampf(st.globalAlpha, 0.0f, 1.0f);
    op.blend       = composite_mode(st.globalCompositeOperation);
    op.clip        = st.clip;
    op.width       = st.lineWidth;
    op.cap         = cap_of(st.lineCap);
    op.join        = join_of(st.lineJoin);
    op.miter       = st.miterLimit;
    op.svg_miter   = st.lineJoin == "miter";
    op.dash        = st.dash;
    op.dash_offset = st.lineDashOffset;
    op.shadow      = st.shadowColor;
    op.shadow_blur = st.shadowBlur;
    op.shadow_x    = st.shadowOffsetX;
    op.shadow_y    = st.shadowOffsetY;
    return op;
}

} // namespace

namespace {

// ctx.fillRule as a FillRule; or the HTML canvas's word for one call, any
// other word leaving the state's.
FillRule rule_of(const CanvasState& st) { return st.fillRule == 0 ? FillRule::OddEven : FillRule::Winding; }

FillRule rule_of(const CanvasState& st, const std::string& word)
{
    if (word == "evenodd")
        return FillRule::OddEven;
    if (word == "nonzero")
        return FillRule::Winding;
    return rule_of(st);
}

} // namespace

void CanvasContext::fill() { fill(std::string()); }

void CanvasContext::fill(const std::string& rule)
{
    DIL_CANVAS_BEGIN;
    if (cv.path_.isEmpty())
        return;
    Canvas::Op op = op_from(*this);
    op.kind  = Canvas::Op::Kind::Fill;
    op.rule  = rule_of(*this, rule);
    op.style = fillStyle;
    op.path  = cv.path_;
    const Canvas::BoxHint& h = cv.box_hint_;
    if (h.steps > 0 && h.steps == cv.path_.steps().size())
    {
        op.box   = true;
        op.box_a = h.a;
        op.box_b = h.b;
        op.box_r = h.r;
    }
    cv.record(std::move(op));
}

void CanvasContext::stroke()
{
    DIL_CANVAS_BEGIN;
    if (cv.path_.isEmpty())
        return;
    Canvas::Op op = op_from(*this);
    op.kind  = Canvas::Op::Kind::Stroke;
    op.style = strokeStyle;
    op.path  = cv.path_;
    cv.record(std::move(op));
}

void CanvasContext::clip() { clip(std::string()); }

void CanvasContext::clip(const std::string& rule)
{
    DIL_CANVAS_BEGIN;
    cv.state_.clip = cv.add_clip(cv.path_, rule_of(*this, rule));
    pull();
}

bool CanvasContext::isPointInPath(float x, float y) { return isPointInPath(x, y, std::string()); }

bool CanvasContext::isPointInPath(float x, float y, const std::string& rule)
{
    if (!canvas_)
        return false;
    push();
    Path p;
    build_path(canvas_->path_, Mat2D{}, p);
    // The path was put through the transform as it was built, and the point is
    // in the canvas's own coordinates, as HTML's isPointInPath()
    // takes it: not transformed again.
    return !p.empty() && path_fill_contains(p, Vec2(x, y), rule_of(*this, rule));
}

void CanvasContext::fillRect(float x, float y, float w, float h)
{
    DIL_CANVAS_BEGIN;
    Canvas::Op op = op_from(*this);
    op.kind  = Canvas::Op::Kind::Fill;
    op.style = fillStyle;
    const Vec2 a = xf.map(Vec2(x, y)), b = xf.map(Vec2(x + w, y)), c = xf.map(Vec2(x + w, y + h)),
               d = xf.map(Vec2(x, y + h));
    op.path.moveTo(a.x, a.y);
    op.path.lineTo(b.x, b.y);
    op.path.lineTo(c.x, c.y);
    op.path.lineTo(d.x, d.y);
    op.path.closeSubpath();
    Canvas::BoxHint hint;
    if (box_hint(hint, xf, x, y, w, h, 0.0f, op.path.steps().size()))
    {
        op.box   = true;
        op.box_a = hint.a;
        op.box_b = hint.b;
    }
    cv.record(std::move(op));
}

void CanvasContext::strokeRect(float x, float y, float w, float h)
{
    DIL_CANVAS_BEGIN;
    Canvas::Op op = op_from(*this);
    op.kind  = Canvas::Op::Kind::Stroke;
    op.style = strokeStyle;
    const Vec2 a = xf.map(Vec2(x, y)), b = xf.map(Vec2(x + w, y)), c = xf.map(Vec2(x + w, y + h)),
               d = xf.map(Vec2(x, y + h));
    op.path.moveTo(a.x, a.y);
    op.path.lineTo(b.x, b.y);
    op.path.lineTo(c.x, c.y);
    op.path.lineTo(d.x, d.y);
    op.path.closeSubpath();
    cv.record(std::move(op));
}

void CanvasContext::clearRect(float x, float y, float w, float h)
{
    DIL_CANVAS_BEGIN;
    // The whole Canvas, untransformed and unclipped: everything kept so far
    // goes, rather than a clear drawn over it.
    const bool identity = xf.a == 1.0f && xf.b == 0.0f && xf.c == 0.0f && xf.d == 1.0f && xf.tx == 0.0f &&
                          xf.ty == 0.0f;
    const bool whole = identity && x <= 0.0f && y <= 0.0f && x + w >= cv.width_dp() && y + h >= cv.height_dp();
    if (whole && cv.state_.clip < 0)
    {
        cv.clear_all();
        return;
    }
    // Under a clip, what lay inside it goes, and the clear is kept for what
    // was drawn there under no clip or a wider one: an onPaint that clears
    // under a clip it never restored added a frame's ops to the list on
    // every frame, all drawn again each time (review 2026-11-03).
    if (whole)
        cv.clear_within(cv.state_.clip);
    Canvas::Op op = op_from(*this);
    op.kind  = Canvas::Op::Kind::Clear;
    op.blend = BlendMode::DestinationOut;   // drawn opaque: what it covers goes, edges anti-aliased
    op.shadow = Color::rgba(0, 0, 0, 0);
    op.alpha = 1.0f;
    const Vec2 a = xf.map(Vec2(x, y)), b = xf.map(Vec2(x + w, y)), c = xf.map(Vec2(x + w, y + h)),
               d = xf.map(Vec2(x, y + h));
    op.path.moveTo(a.x, a.y);
    op.path.lineTo(b.x, b.y);
    op.path.lineTo(c.x, c.y);
    op.path.lineTo(d.x, d.y);
    op.path.closeSubpath();
    cv.record(std::move(op));
}

void CanvasContext::reset()
{
    if (!canvas_)
        return;
    Canvas& cv = *canvas_;
    // reset(): the state, the path, the clip, and what has been drawn.
    cv.state_ = CanvasState();
    cv.stack().clear();
    cv.path().clear();
    cv.box_hint_.steps = 0;
    cv.clear_all();
    pull();
}

void CanvasContext::save()
{
    DIL_CANVAS_BEGIN;
    cv.stack().push_back(cv.state_);
}

void CanvasContext::restore()
{
    DIL_CANVAS_BEGIN;
    if (!cv.stack().empty())
    {
        cv.state_ = cv.stack().back();
        cv.stack().pop_back();
    }
    pull();
}

void CanvasContext::translate(float x, float y)
{
    DIL_CANVAS_BEGIN;
    cv.state_.xf = cv.state_.xf * Mat2D::translate(x, y);
    pull();
}

void CanvasContext::scale(float x, float y)
{
    DIL_CANVAS_BEGIN;
    cv.state_.xf = cv.state_.xf * Mat2D::scaling(x, y);
    pull();
}

void CanvasContext::rotate(float radians)
{
    DIL_CANVAS_BEGIN;
    cv.state_.xf = cv.state_.xf * Mat2D::rotation(radians * 57.2957795f);
    pull();
}

void CanvasContext::setTransform(float a, float b, float c, float d, float e, float f)
{
    DIL_CANVAS_BEGIN;
    Mat2D m;
    m.a  = a;
    m.b  = b;
    m.c  = c;
    m.d  = d;
    m.tx = e;
    m.ty = f;
    cv.state_.xf = m;
    pull();
}

void CanvasContext::transform(float a, float b, float c, float d, float e, float f)
{
    DIL_CANVAS_BEGIN;
    Mat2D m;
    m.a  = a;
    m.b  = b;
    m.c  = c;
    m.d  = d;
    m.tx = e;
    m.ty = f;
    cv.state_.xf = cv.state_.xf * m;
    pull();
}

void CanvasContext::resetTransform()
{
    DIL_CANVAS_BEGIN;
    cv.state_.xf = Mat2D{};
    pull();
}

namespace {

// Dashes, linked by setLineDash() alone (dil_path_dash.cpp).
void (*g_dasher)(const Path&, const float*, int, float, Path&) = nullptr;

// Gradients, linked by the create*Gradient() calls alone (dil_gradient.cpp).
struct GradientHooks
{
    bool (*begin)(DrawList&, const GradientSpec&, DrawIdx&);
    void (*end)(DrawList&, const GradientSpec&, DrawIdx);
};
const GradientHooks* g_gradients = nullptr;

void use_gradients()
{
    static const GradientHooks h = { &begin_gradient, &end_gradient };
    g_gradients = &h;
}

} // namespace

void CanvasContext::setLineDash(const std::vector<float>& d)
{
    DIL_CANVAS_BEGIN;
    g_dasher = &dash_path;
    // An odd count is the pattern twice, as the HTML canvas has it; a negative
    // or non-finite length leaves it as it was.
    for (float v : d)
        if (!(v >= 0.0f) || v > 1e30f)
            return;
    std::vector<float> p = d;
    if (p.size() % 2 == 1)
        p.insert(p.end(), d.begin(), d.end());
    cv.state_.dash = p;
    pull();
}

std::vector<double> CanvasContext::getLineDash()
{
    if (canvas_)
        push();
    return std::vector<double>(dash.begin(), dash.end());
}

CanvasGradient CanvasContext::createLinearGradient(float x0, float y0, float x1, float y1)
{
    use_gradients();
    CanvasGradient g;
    g.d       = std::make_shared<CanvasGradient::Data>();
    g.d->kind = GradientKind::Linear;
    g.d->x0 = x0;
    g.d->y0 = y0;
    g.d->x1 = x1;
    g.d->y1 = y1;
    return g;
}

CanvasGradient CanvasContext::createRadialGradient(float x0, float y0, float r0, float x1, float y1, float r1)
{
    use_gradients();
    CanvasGradient g;
    g.d       = std::make_shared<CanvasGradient::Data>();
    g.d->kind = GradientKind::Radial;
    g.d->x0 = x0;
    g.d->y0 = y0;
    g.d->r0 = r0;
    g.d->x1 = x1;
    g.d->y1 = y1;
    g.d->r1 = r1;
    return g;
}

CanvasGradient CanvasContext::createConicalGradient(float x, float y, float angle)
{
    use_gradients();
    CanvasGradient g;
    g.d        = std::make_shared<CanvasGradient::Data>();
    g.d->kind  = GradientKind::Conical;
    g.d->x0    = x;
    g.d->y0    = y;
    g.d->angle = angle * 57.2957795f;
    return g;
}

namespace {

CanvasPattern pattern_of(const std::string& repetition)
{
    use_pattern();
    CanvasPattern p;
    p.rep_x = repetition.empty() || repetition == "repeat" || repetition == "repeat-x";
    p.rep_y = repetition.empty() || repetition == "repeat" || repetition == "repeat-y";
    return p;
}

} // namespace

CanvasPattern CanvasContext::createPattern(const std::string& source, const std::string& repetition)
{
    CanvasPattern p = pattern_of(repetition);
    p.source = source;
    if (canvas_)
        canvas_->image_for(source);
    return p;
}

CanvasPattern CanvasContext::createPattern(Item* image, const std::string& repetition)
{
    CanvasPattern p = pattern_of(repetition);
    p.image = image ? image->as_image() : nullptr;
    return p;
}

namespace {

void image_op(CanvasContext& ctx, Canvas& cv, Canvas::Op&& op)
{
    op.kind = Canvas::Op::Kind::Image;
    cv.record(std::move(op));
    (void)ctx;
}

} // namespace

void CanvasContext::drawImage(const std::string& src, float dx, float dy)
{
    DIL_CANVAS_BEGIN;
    Canvas::Op op = op_from(*this);
    op.src = src;
    op.dx  = dx;
    op.dy  = dy;
    cv.image_for(src);
    image_op(*this, cv, std::move(op));
}

void CanvasContext::drawImage(const std::string& src, float dx, float dy, float dw, float dh)
{
    DIL_CANVAS_BEGIN;
    Canvas::Op op = op_from(*this);
    op.src = src;
    op.dx  = dx;
    op.dy  = dy;
    op.dw  = dw;
    op.dh  = dh;
    cv.image_for(src);
    image_op(*this, cv, std::move(op));
}

void CanvasContext::drawImage(const std::string& src, float sx, float sy, float sw, float sh, float dx, float dy,
                              float dw, float dh)
{
    DIL_CANVAS_BEGIN;
    Canvas::Op op = op_from(*this);
    op.src = src;
    op.sx = sx;
    op.sy = sy;
    op.sw = sw;
    op.sh = sh;
    op.dx = dx;
    op.dy = dy;
    op.dw = dw;
    op.dh = dh;
    cv.image_for(src);
    image_op(*this, cv, std::move(op));
}

void CanvasContext::drawImage(Item* src, float dx, float dy)
{
    DIL_CANVAS_BEGIN;
    Canvas::Op op = op_from(*this);
    op.image = src ? src->as_image() : nullptr;
    op.dx    = dx;
    op.dy    = dy;
    image_op(*this, cv, std::move(op));
}

void CanvasContext::drawImage(Item* src, float dx, float dy, float dw, float dh)
{
    DIL_CANVAS_BEGIN;
    Canvas::Op op = op_from(*this);
    op.image = src ? src->as_image() : nullptr;
    op.dx    = dx;
    op.dy    = dy;
    op.dw    = dw;
    op.dh    = dh;
    image_op(*this, cv, std::move(op));
}

void CanvasContext::drawImage(Item* src, float sx, float sy, float sw, float sh, float dx, float dy, float dw,
                              float dh)
{
    DIL_CANVAS_BEGIN;
    Canvas::Op op = op_from(*this);
    op.image = src ? src->as_image() : nullptr;
    op.sx = sx;
    op.sy = sy;
    op.sw = sw;
    op.sh = sh;
    op.dx = dx;
    op.dy = dy;
    op.dw = dw;
    op.dh = dh;
    image_op(*this, cv, std::move(op));
}

namespace {

// Null for a size no ImageData can have. `width` and `height` are fields a
// script may write (`d.width = n` after createImageData), so they are held to
// what image_data_size() lets createImageData and getImageData make: taken as
// they came, a width of 1e6 asked for terabytes (an abort with exceptions off)
// and, on a 32-bit build, wrapped to a short buffer handed to the GPU as a
// texture of the full size (review 2026-11-06).
std::shared_ptr<Canvas::Op::Pixels> pixels_of(const CanvasImageData& d)
{
    int iw = 0, ih = 0;
    if (!image_data_size((float)d.width, (float)d.height, iw, ih) || iw <= 0 || ih <= 0)
        return nullptr;
    auto px = std::make_shared<Canvas::Op::Pixels>();
    px->w = iw;
    px->h = ih;
    px->rgba.resize((size_t)iw * (size_t)ih * 4);
    for (size_t i = 0; i < px->rgba.size() && i < d.data.size(); ++i)
        px->rgba[i] = (uint8_t)(d.data[i] < 0 ? 0 : (d.data[i] > 255 ? 255 : d.data[i]));
    return px;
}

} // namespace

void CanvasContext::drawImage(const CanvasImageData& src, float dx, float dy)
{
    DIL_CANVAS_BEGIN;
    if (src.width <= 0 || src.height <= 0)
        return;
    Canvas::Op op = op_from(*this);
    op.pixels = pixels_of(src);
    if (!op.pixels)
        return;
    op.dx     = dx;
    op.dy     = dy;
    image_op(*this, cv, std::move(op));
}

namespace {

// The font in force, parsed, and its metrics at `px` device pixels.
struct FontNow
{
    std::string    family;
    float          size = 10.0f;   // user units
    int            weight = 400;
    bool           italic = false;
    font::Selected sel;
};

FontNow font_now(const std::string& f)
{
    FontNow n;
    parse_font(f, n.family, n.size, n.weight, n.italic);
    n.sel = font::select(font::text_family(n.family, true), n.weight, n.italic);
    return n;
}

float text_width(const FontNow& fn, const std::string& s, float k)
{
    if (s.empty() || !fn.sel.face)
        return 0.0f;
    font::Style st;
    st.face        = fn.sel.face;
    st.px          = fn.size * k;
    st.fake_bold   = fn.sel.fake_bold;
    st.fake_italic = fn.sel.fake_italic;
    font::Layout lay;
    font::lay_out(lay, st, s.data(), s.data() + s.size(), 0.0f, font::Wrap::None, 0, font::Elide::None);
    return lay.w / k;
}

// Where the text's box starts, left and top, for textAlign and textBaseline.
Vec2 text_origin(const FontNow& fn, const std::string& align, const std::string& baseline, float x, float y,
                 float w, float k)
{
    const float asc  = fn.sel.face ? font::ascent(fn.sel.face, fn.size * k) / k : fn.size * 0.8f;
    const float desc = fn.sel.face ? -font::descent(fn.sel.face, fn.size * k) / k : fn.size * 0.2f;
    float ox = x;
    if (align == "end" || align == "right")
        ox = x - w;
    else if (align == "center")
        ox = x - w * 0.5f;
    float top = y - asc;   // alphabetic
    if (baseline == "top" || baseline == "hanging")
        top = y;
    else if (baseline == "middle")
        top = y - (asc + desc) * 0.5f;
    else if (baseline == "bottom" || baseline == "ideographic")
        top = y - (asc + desc);
    return Vec2(ox, top);
}

} // namespace

void CanvasContext::fillText(const std::string& s, float x, float y, float max_width)
{
    DIL_CANVAS_BEGIN;
    if (s.empty())
        return;
    Canvas::Op op = op_from(*this);
    op.kind  = Canvas::Op::Kind::Text;
    op.style = fillStyle;
    const FontNow fn = font_now(font);
    op.text      = s;
    op.family    = fn.family;
    op.font_px   = fn.size;
    op.weight    = fn.weight;
    op.italic    = fn.italic;
    op.align     = textAlign;
    op.baseline  = textBaseline;
    op.dx        = x;
    op.dy        = y;
    op.max_width = max_width;
    cv.record(std::move(op));
}

void CanvasContext::strokeText(const std::string& s, float x, float y, float max_width)
{
    DIL_CANVAS_BEGIN;
    if (s.empty())
        return;
    (void)max_width;
    // The outlines, stroked as a path is; the current path is left as it was.
    const FontNow fn = font_now(font);
    const float   w  = text_width(fn, s, 1.0f);
    const Vec2    o  = text_origin(fn, textAlign, textBaseline, x, y, w, 1.0f);
    // text_origin() gives the top of the line; its baseline is an ascent down.
    const float asc = fn.sel.face ? font::ascent(fn.sel.face, fn.size) : fn.size * 0.8f;
    Path glyphs;
    glyphs.set_tolerance(0.05f);
    add_text_outline(glyphs, fn.family.c_str(), fn.size, fn.weight, fn.italic, s.c_str(), Vec2(o.x, o.y + asc),
                     true);
    Canvas::Op op = op_from(*this);
    op.kind  = Canvas::Op::Kind::Stroke;
    op.style = strokeStyle;
    for (int i = 0; i < glyphs.contour_count(); ++i)
    {
        const Vec2* pts = glyphs.contour(i);
        for (int k = 0; k < glyphs.contour_size(i); ++k)
        {
            const Vec2 q = xf.map(pts[k]);
            if (k == 0)
                op.path.moveTo(q.x, q.y);
            else
                op.path.lineTo(q.x, q.y);
        }
        op.path.closeSubpath();
    }
    cv.record(std::move(op));
}

CanvasTextMetrics CanvasContext::measureText(const std::string& s)
{
    CanvasTextMetrics m;
    if (canvas_)
        push();
    const float k = canvas_ && canvas_->last_s_ > 0.0f ? canvas_->last_s_ : 1.0f;
    m.width = text_width(font_now(font), s, k);
    return m;
}

CanvasImageData CanvasContext::getImageData(float x, float y, float w, float h)
{
    if (!canvas_)
        return CanvasImageData{};
    push();
    int iw = 0, ih = 0;
    if (!image_data_size(ceilf(w), ceilf(h), iw, ih) || !(fabsf(x) < 1e9f && fabsf(y) < 1e9f))
        return CanvasImageData{};
    return canvas_->pixels((int)floorf(x), (int)floorf(y), iw, ih);
}

void CanvasContext::putImageData(const CanvasImageData& d, float dx, float dy)
{
    DIL_CANVAS_BEGIN;
    if (d.width <= 0 || d.height <= 0)
        return;
    // Untransformed, unclipped and unblended: the pixels replace what is there.
    Canvas::Op op;
    op.kind   = Canvas::Op::Kind::Put;
    op.blend  = BlendMode::Copy;
    op.pixels = pixels_of(d);
    if (!op.pixels)
        return;
    op.dx     = dx;
    op.dy     = dy;
    cv.record(std::move(op));
}

CanvasImageData CanvasContext::createImageData(float w, float h)
{
    CanvasImageData d;
    if (!image_data_size(fabsf(w), fabsf(h), d.width, d.height))
        return d;
    d.data.assign((size_t)d.width * d.height * 4, 0);
    return d;
}

CanvasImageData CanvasContext::createImageData(const CanvasImageData& like)
{
    return createImageData((float)like.width, (float)like.height);
}

#undef DIL_CANVAS_BEGIN

//-----------------------------------------------------------------------------
// Drawing the list
//-----------------------------------------------------------------------------

namespace {

TextureId picture_texture(Canvas& cv, const Canvas::Op& op, const Ctx& c, float& w, float& h)
{
    // An element drawn from (drawImage(item), createPattern(item)) is kept by
    // its address in an op replayed every frame until the canvas is cleared:
    // one destroyed since -- a Loader's, a delegate's -- draws nothing rather
    // than freed memory (review 2026-11-03).
    if (op.image && !image_alive(op.image))
        return 0;
    Image* im = op.image ? op.image : (!op.src.empty() ? cv.image_for(op.src) : nullptr);
    if (!im)
        return 0;
    im->pixel_size();   // asks for it, if nothing has yet
    if (im->status() != 1)
        return 0;
    const TextureId t = im->ready_texture(c);
    const Size      s = im->pixel_size();
    w = s.w;
    h = s.h;
    return s.w > 0.0f && s.h > 0.0f ? t : 0;
}

TextureId pattern_texture(Canvas& cv, const CanvasPattern& p, const Ctx& c, float& w, float& h)
{
    Canvas::Op probe;
    probe.image = p.image;
    probe.src   = p.source;
    return picture_texture(cv, probe, c, w, h);
}

TextureId pixels_texture(Canvas::Op::Pixels& px)
{
    if (px.tex && px.gen == gpu::generation())
        return px.tex;
    // Kept straight, as ImageData is; the texture premultiplied, as every one is.
    std::vector<uint8_t> pm(px.rgba.size());
    premultiply_rgba(px.rgba.data(), pm.size() / 4, pm.data());
    px.tex = gpu::create_texture(px.w, px.h, gpu::Format::RGBA8, pm.data());
    px.gen = gpu::generation();
    return px.tex;
}

// What fills or strokes a shape: the style's colour, or white under a
// gradient or a pattern that colours it afterwards. `m` is user space -> where
// it is drawn.
struct StyleScope
{
    DrawList&      dl;
    const Canvas::Op& op;
    const Mat2D&   m;
    GradientSpec   g;
    DrawIdx        mark = 0;
    int            mode = 0;   // 0 colour, 1 gradient, 2 pattern
    uint32_t       col  = 0;

    StyleScope(DrawList& dl_, Canvas& cv, const Canvas::Op& op_, const Mat2D& m_, const Ctx& c)
        : dl(dl_), op(op_), m(m_)
    {
        const CanvasStyle& st = op.style;
        col = st.color.u32();
        if (st.kind == CanvasStyle::Kind::Gradient && st.gradient.d && g_gradients &&
            !st.gradient.d->stops.empty())
        {
            const CanvasGradient::Data& d = *st.gradient.d;
            g.kind  = d.kind;
            g.stops = d.stops.data();
            g.count = (int)d.stops.size();
            const float k = xf_scale(m);
            if (d.kind == GradientKind::Linear)
            {
                g.p0 = m.map(Vec2(d.x0, d.y0));
                g.p1 = m.map(Vec2(d.x1, d.y1));
            }
            else if (d.kind == GradientKind::Radial)
            {
                g.center       = m.map(Vec2(d.x1, d.y1));
                g.radius       = d.r1 * k;
                g.focal        = m.map(Vec2(d.x0, d.y0));
                g.focal_radius = d.r0 * k;
            }
            else
            {
                // A conical gradient's angle is counter-clockwise on screen, as the
                // shader's is (qdrawhelper.cpp: 0 at `angle`); a turn of the
                // canvas, clockwise on screen, takes it back by as much.
                g.center    = m.map(Vec2(d.x0, d.y0));
                g.angle_deg = d.angle - atan2f(m.b, m.a) * 57.2957795f;
            }
            if (g_gradients->begin(dl, g, mark))
            {
                mode = 1;
                col  = 0xFFFFFFFFu;
            }
            else
                col = d.stops.front().col;
        }
        else if (st.kind == CanvasStyle::Kind::Gradient)
            col = st.gradient.d && !st.gradient.d->stops.empty() ? st.gradient.d->stops.front().col : 0u;
        else if (st.kind == CanvasStyle::Kind::Pattern)
        {
            float iw = 0, ih = 0;
            const TextureId t = pattern_texture(cv, st.pattern, c, iw, ih);
            col = 0;
            if (t)
            {
                VariantParams vp;
                vp.p[0] = st.pattern.rep_x ? 1.0f : 0.0f;
                vp.p[1] = st.pattern.rep_y ? 1.0f : 0.0f;
                dl.push_texture(t);
                dl.set_variant(Variant::Pattern, &vp);
                mark = dl.vtx_index();
                mode = 2;
                col  = 0xFFFFFFFFu;
                pw   = iw;
                ph   = ih;
            }
        }
    }

    ~StyleScope()
    {
        if (mode == 1)
            g_gradients->end(dl, g, mark);
        else if (mode == 2)
        {
            // Pattern space: user space over the picture's size.
            Mat2D inv;
            if (invert2d(m, inv))
                dl.remap_uv(mark, Mat2D::scaling(1.0f / pw, 1.0f / ph) * inv);
            dl.set_variant(Variant::None);
            dl.pop_texture();
        }
    }

    float pw = 1.0f, ph = 1.0f;
};

void fill_shape(DrawList& dl, const Path& p, uint32_t col, FillRule rule = FillRule::Winding)
{
    Path split;
    if (split_crossings(p, rule, split))
        fill_path(dl, split, col, FillRule::OddEven);
    else
        fill_path(dl, p, col, rule);
}

} // namespace

void Canvas::draw_ops(DrawList& dl, const Ctx& c, Vec2 origin, float s, bool in_frame)
{
    const Mat2D    px = Mat2D::translate(origin.x, origin.y) * Mat2D::scaling(s, s);
    // The box the layers below open: out to whole pixels of the bitmap's
    // own layer (Canvas::paint), so a shadow, a blend or a clip drawn through
    // one is not resampled half a pixel off on its way back.
    const ClipRect box{ floorf(origin.x), floorf(origin.y), ceilf(origin.x + width_dp() * s),
                        ceilf(origin.y + height_dp() * s) };
    const uint32_t font_gen = font::generation();
    const uint32_t atlas    = font::atlas_epoch();
    const int      gfx_gen  = graphics_generation();

    // One op's triangles.
    auto geometry = [&](Op& op) {
        const Mat2D m = px * op.xf;   // user space -> where it is drawn
        switch (op.kind)
        {
        case Op::Kind::Fill:
        case Op::Kind::Clear:
        {
            Path p;
            build_path(op.path, px, p);
            if (op.kind == Op::Kind::Clear)
            {
                fill_shape(dl, p, 0xFFFFFFFFu);
                break;
            }
            // A path of many points, in a colour, under renderTarget:
            // Canvas.FramebufferObject: the GPU fills it as it is.
            int points = 0;
            for (int ci = 0; ci < p.contour_count(); ++ci)
                points += p.contour_size(ci);
            if (stencil_fill && op.style.kind == CanvasStyle::Kind::Color && points > kStencilPoints)
            {
                const uint32_t col = op.style.color.u32();
                if (col >> 24)
                    stencil_fill(dl, p, col, op.rule);
                break;
            }
            StyleScope sc(dl, *this, op, m, c);
            if (sc.col >> 24)
                fill_shape(dl, p, sc.col, op.rule);
            break;
        }
        case Op::Kind::Stroke:
        {
            if (!(op.width > 0.0f))
                break;
            // A stretch or a skew -- anything but a turn and one scale --
            // makes the line wider one way than the other, as a pen's
            // is (it strokes in user space): the path goes back to user space
            // and is stroked there, under the transform. A turn and one scale
            // are stroked where they are drawn, the width scaled.
            const Mat2D& x  = op.xf;
            const float  n0 = x.a * x.a + x.b * x.b, n1 = x.c * x.c + x.d * x.d;
            const float  e  = 1e-3f * (n0 + n1);
            Mat2D        inv;
            const bool   user = (fabsf(x.a * x.c + x.b * x.d) > e || fabsf(n0 - n1) > e) && invert2d(x, inv);
            const float  k    = user ? 1.0f : xf_scale(op.xf) * s;
            Path p;
            if (user)
            {
                // Flattened finely enough for the most it is stretched.
                p.set_tolerance(p.tolerance() / (sqrtf(fmaxf(n0, n1)) * s));
                build_path(op.path, inv, p);
            }
            else
                build_path(op.path, px, p);
            if (!op.dash.empty() && g_dasher)
            {
                // The pattern goes to the pen, which measures it and the
                // offset in line widths (as the reference does): [4, 2] at lineWidth 2
                // is 8 on, 4 off -- not the HTML canvas's user units.
                const float unit = k * op.width;
                std::vector<float> pat(op.dash);
                float total = 0.0f;
                for (float& v : pat)
                {
                    v *= unit;
                    total += v;
                }
                if (total > 0.0f)
                {
                    Path d;
                    g_dasher(p, pat.data(), (int)pat.size(), op.dash_offset * unit, d);
                    p = d;
                }
            }
            StrokeStyle ss;
            ss.width       = op.width * k;
            ss.cap         = op.cap;
            ss.join        = op.join;
            // A written "miter" is SVG's: its ratio, bevelled past it. Unwritten,
            // the limit is a pen's, and an over-long miter is cut off rather
            // than bevelled.
            ss.miter_limit = op.svg_miter ? op.miter : miter_from_pen(op.miter);
            ss.miter_clip  = !op.svg_miter;
            StyleScope sc(dl, *this, op, m, c);
            if (sc.col >> 24)
            {
                if (user)
                    dl.push_transform(m);
                stroke_path(dl, p, sc.col, ss);
                if (user)
                    dl.pop_transform();
            }
            break;
        }
        case Op::Kind::Text:
        {
            const FontNow fn = [&] {
                FontNow n;
                n.family = op.family;
                n.size   = op.font_px;
                n.weight = op.weight;
                n.italic = op.italic;
                n.sel    = font::select(font::text_family(n.family, true), n.weight, n.italic);
                return n;
            }();
            if (!fn.sel.face)
                break;
            const float k = xf_scale(op.xf) * s;
            if (k <= 0.0f)
                break;
            font::Style st;
            st.face        = fn.sel.face;
            st.px          = fn.size * k;
            st.fake_bold   = fn.sel.fake_bold;
            st.fake_italic = fn.sel.fake_italic;
            font::Layout lay;
            const char* b = op.text.data();
            font::lay_out(lay, st, b, b + op.text.size(), 0.0f, font::Wrap::None, 0, font::Elide::None);
            const float w  = lay.w / k;
            float       sx = 1.0f;
            if (op.max_width > 0.0f && w > op.max_width)
                sx = op.max_width / w;
            const Vec2 o = text_origin(fn, op.align, op.baseline, op.dx, op.dy, w * sx, k);
            // Glyph pixels back into user space, then where they are drawn.
            dl.push_transform(m * Mat2D::translate(o.x, o.y) * Mat2D::scaling(sx / k, 1.0f / k));
            uint32_t col = op.style.color.u32();
            if (op.style.kind == CanvasStyle::Kind::Gradient)
                col = op.style.gradient.d && !op.style.gradient.d->stops.empty()
                          ? op.style.gradient.d->stops.front().col : 0u;
            font::Span one;
            one.from = 0;
            one.to   = op.text.size();
            font::draw(&dl, st, lay, b, &one, 1, Vec2(0.0f, 0.0f), col);
            dl.pop_transform();
            break;
        }
        case Op::Kind::Image:
        {
            float iw = 0, ih = 0;
            TextureId t = 0;
            if (op.pixels)
            {
                t  = pixels_texture(*op.pixels);
                iw = (float)op.pixels->w;
                ih = (float)op.pixels->h;
            }
            else
                t = picture_texture(*this, op, c, iw, ih);
            if (!t)
                break;
            const float sx = op.sw >= 0.0f ? op.sx : 0.0f, sy = op.sh >= 0.0f ? op.sy : 0.0f;
            const float sw = op.sw >= 0.0f ? op.sw : iw, sh = op.sh >= 0.0f ? op.sh : ih;
            const float dw = op.dw >= 0.0f ? op.dw : sw, dh = op.dh >= 0.0f ? op.dh : sh;
            const Vec2 p[4] = { m.map(Vec2(op.dx, op.dy)), m.map(Vec2(op.dx + dw, op.dy)),
                                m.map(Vec2(op.dx + dw, op.dy + dh)), m.map(Vec2(op.dx, op.dy + dh)) };
            const Vec2 uv[4] = { Vec2(sx / iw, sy / ih), Vec2((sx + sw) / iw, sy / ih),
                                 Vec2((sx + sw) / iw, (sy + sh) / ih), Vec2(sx / iw, (sy + sh) / ih) };
            // The source rectangle is copied out and scaled with
            // nearest-neighbour sampling: a part of the picture, or a
            // picture drawn at another size, is unfiltered, and nothing past
            // the rectangle (the next sprite of a sheet) is read into it.
            const bool    part  = sx != 0.0f || sy != 0.0f || sw != iw || sh != ih;
            const bool    fast  = part || dw != sw || dh != sh;
            const Sampler was   = dl.sampler();
            if (fast)
                dl.set_sampler(Sampler::Nearest);
            dl.add_image_quad(t, p, uv);
            if (fast)
                dl.set_sampler(was);
            break;
        }
        case Op::Kind::Put:
        {
            if (!op.pixels)
                break;
            const TextureId t = pixels_texture(*op.pixels);
            if (!t)
                break;
            const Vec2 a = px.map(Vec2(op.dx, op.dy));
            const Vec2 b = px.map(Vec2(op.dx + (float)op.pixels->w, op.dy + (float)op.pixels->h));
            dl.add_image(t, a, b);
            break;
        }
        }
    };

    // An op, from its recording when it has one that still holds.
    auto draw = [&](Op& op) {
        const bool can_cache = in_frame && !op.uncacheable && op.style.kind == CanvasStyle::Kind::Color &&
                               (op.kind == Op::Kind::Fill || op.kind == Op::Kind::Stroke ||
                                op.kind == Op::Kind::Clear || op.kind == Op::Kind::Text);
        if (!can_cache)
        {
            geometry(op);
            return;
        }
        if (op.cached && op.key_s == s && op.key_font == font_gen && op.key_atlas == atlas &&
            op.key_gfx == gfx_gen)
        {
            dl.replay(op.mesh, origin);
            return;
        }
        const RecordMark mark = dl.record_begin();
        geometry(op);
        if (dl.record_end(mark, origin, op.mesh))
        {
            op.cached   = true;
            op.key_s    = s;
            op.key_font = font_gen;
            op.key_atlas = atlas;
            op.key_gfx  = gfx_gen;
            dl.replay(op.mesh, origin);
        }
        else
        {
            op.uncacheable = true;
            geometry(op);
        }
    };

    // A stroke is one shape, painted once: the painter fills the outline of the
    // whole line, and so does the HTML canvas. stroke_path() draws a piece
    // for every segment, so a see-through line that crosses itself -- a grid
    // drawn as one path, a highlighter's scribble, a thick curve turning
    // tightly -- came out darker wherever it lay on itself, and under a
    // composite mode that adds up ("lighter", "xor") even an opaque one
    // glittered where its pieces overlap. Such a stroke is drawn opaque into
    // a layer the size of its own box and that is laid down with the alpha
    // and the mode; one that cannot overlap (a line, a rectangle, a circle)
    // is drawn as before, and so is an opaque one drawn plainly.
    auto painted_once = [&](Op& op, ClipRect& where) {
        if (op.kind != Op::Kind::Stroke || !(op.width > 0.0f))
            return false;
        const uint32_t a = op.style.kind == CanvasStyle::Kind::Color ? op.style.color.u32() >> 24 : 255u;
        if (a == 0u || !(op.alpha > 0.0f) ||
            (a == 255u && !(op.alpha < 1.0f) && op.blend == BlendMode::Normal))
            return false;
        if (op.once_s != s)
        {
            op.once_s = s;
            op.once   = false;
            Path p;
            build_path(op.path, px, p);
            const Mat2D& x = op.xf;
            const float  w = op.width * s * sqrtf(fmaxf(x.a * x.a + x.b * x.b, x.c * x.c + x.d * x.d));
            if (stroke_overlaps(p, w))
            {
                float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
                for (int ci = 0; ci < p.contour_count(); ++ci)
                {
                    const Vec2* q = p.contour(ci);
                    for (int i = 0, n = p.contour_size(ci); i < n; ++i)
                    {
                        x0 = fminf(x0, q[i].x); y0 = fminf(y0, q[i].y);
                        x1 = fmaxf(x1, q[i].x); y1 = fmaxf(y1, q[i].y);
                    }
                }
                // What a join or a cap reaches past the line: a miter up to
                // its limit, a square cap half a width times root two.
                const float reach = w * 0.5f * (op.join == Join::Miter ? fmaxf(op.miter, 1.5f) : 1.5f) + 2.0f;
                op.once_box = ClipRect{ x0 - reach - origin.x, y0 - reach - origin.y, x1 + reach - origin.x,
                                        y1 + reach - origin.y };
                op.once     = true;
            }
        }
        if (!op.once)
            return false;
        // Where that is now, on whole pixels and no more of it than the
        // canvas shows. Nothing of it: nothing to lay down, drawn plainly.
        where = ClipRect{ fmaxf(box.x0, floorf(origin.x + op.once_box.x0)),
                          fmaxf(box.y0, floorf(origin.y + op.once_box.y0)),
                          fminf(box.x1, ceilf(origin.x + op.once_box.x1)),
                          fminf(box.y1, ceilf(origin.y + op.once_box.y1)) };
        return !where.empty();
    };

    // An op with what it is drawn under: its alpha, its composite mode, its
    // shadow -- the last two, when they need one, in a layer of its own.
    auto draw_op = [&](Op& op) {
        const bool shadow = (op.shadow.u32() >> 24) != 0 &&
                            (op.shadow_blur > 0.0f || op.shadow_x != 0.0f || op.shadow_y != 0.0f) &&
                            op.kind != Op::Kind::Clear && op.kind != Op::Kind::Put;
        const bool shader_blend = blend_needs_shader(op.blend);
        // A rectangle's shadow, in a colour, over what is there: worked out
        // per pixel, the same Gaussian the layer's blur would have drawn.
        const bool box_shadow = shadow && op.box && op.kind == Op::Kind::Fill &&
                                op.style.kind == CanvasStyle::Kind::Color && op.blend == BlendMode::Normal;
        if (box_shadow)
        {
            const float    k = (float)(op.style.color.u32() >> 24) / 255.0f * op.alpha;
            const uint32_t a = (uint32_t)((float)(op.shadow.u32() >> 24) * k + 0.5f);
            draw_gaussian_shadow(dl, px.map(op.box_a), px.map(op.box_b), Corners(op.box_r * s),
                                 op.shadow_blur * s, Vec2(op.shadow_x * s, op.shadow_y * s),
                                 (op.shadow.u32() & 0x00FFFFFFu) | (a << 24));
        }
        ClipRect   once_at{};
        const bool once = painted_once(op, once_at);
        int lp = -1;
        if ((shadow && !box_shadow) || shader_blend)
        {
            const float pad = shadow ? (op.shadow_blur * kBlurReach + fmaxf(fabsf(op.shadow_x), fabsf(op.shadow_y))) * s
                                     : 0.0f;
            lp = dl.begin_layer(ClipRect{ floorf(box.x0 - pad), floorf(box.y0 - pad), ceilf(box.x1 + pad),
                                          ceilf(box.y1 + pad) });
        }
        else if (op.blend != BlendMode::Normal && !once)
            dl.push_blend(op.blend);
        if (once)
        {
            const Color kept = op.style.color;
            float       a    = op.alpha;
            if (op.style.kind == CanvasStyle::Kind::Color)
            {
                a *= (float)(kept.u32() >> 24) / 255.0f;
                op.style.color = Color(kept.u32() | 0xFF000000u);
            }
            const int one = dl.begin_layer(once_at);
            draw(op);
            op.style.color = kept;
            // Its mode, when no layer around it carries that already.
            LayerBack back;
            back.blend = lp >= 0 ? BlendMode::Normal : op.blend;
            dl.end_layer(one, EffectParams{}, a, nullptr, &back);
        }
        else
        {
            if (op.alpha < 1.0f)
                dl.push_opacity(op.alpha);
            draw(op);
            if (op.alpha < 1.0f)
                dl.pop_opacity();
        }
        if (lp >= 0)
        {
            EffectParams fx;
            if (shadow)
            {
                fx.kind     = EffectKind::Shadow;
                fx.radius   = op.shadow_blur * s;
                fx.offset_x = op.shadow_x * s;
                fx.offset_y = op.shadow_y * s;
                fx.color    = op.shadow.u32();
            }
            LayerBack back;
            back.blend = shader_blend ? op.blend : BlendMode::Normal;
            dl.end_layer(lp, fx, 1.0f, nullptr, &back);
        }
        else if (op.blend != BlendMode::Normal && !once)
            dl.pop_blend();
    };

    // The masks the clips are read through, each drawn once, its parent's first.
    std::vector<char> made(clips_.size(), 0);
    std::function<void(int)> mask = [&](int k) {
        if (k < 0 || made[(size_t)k])
            return;
        made[(size_t)k] = 1;
        const Clip& cl = *clips_[(size_t)k];
        mask(cl.parent);
        const int m = dl.begin_layer(box, 0, 0, false, true);
        Path p;
        build_path(cl.path, px, p);
        if (cl.parent >= 0)
        {
            const int in = dl.begin_layer(box);
            fill_shape(dl, p, 0xFFFFFFFFu, cl.rule);
            LayerBack back;
            back.variant   = Variant::OpacityMask;
            back.vp.p[5]   = 1.0f;
            back.tex1      = clips_[(size_t)cl.parent].get();
            back.map_frame = true;
            back.clip      = box;
            dl.end_layer(in, EffectParams{}, 1.0f, nullptr, &back);
        }
        else
            fill_shape(dl, p, 0xFFFFFFFFu, cl.rule);
        dl.tag_pass(&cl, m);
        LayerBack hide;
        hide.hide = true;
        dl.end_layer(m, EffectParams{}, 1.0f, nullptr, &hide);
    };

    // A layer drawn back through clip `k`'s mask, with `blend`.
    auto through_mask = [&](int layer_id, int k, BlendMode blend) {
        LayerBack back;
        back.variant   = Variant::OpacityMask;
        back.vp.p[5]   = 1.0f;
        back.tex1      = clips_[(size_t)k].get();
        back.map_frame = true;
        back.clip      = box;
        back.blend     = blend;
        dl.end_layer(layer_id, EffectParams{}, 1.0f, nullptr, &back);
    };

    // Runs of ops under one clip, each run in a layer drawn back through its
    // mask. An op whose composite mode reads what is already there -- a
    // clearRect is destination-out -- would find only the run's own empty
    // layer, so it is drawn alone and composited onto the canvas through the
    // mask instead; only for a mode that leaves the canvas as it was where
    // nothing is drawn, which is what the mask's outside is.
    auto keeps_where_empty = [](BlendMode m) {
        return m == BlendMode::Add || m == BlendMode::Multiply || m == BlendMode::Screen ||
               m == BlendMode::Lighten || m == BlendMode::SourceAtop || m == BlendMode::DestinationOver ||
               m == BlendMode::DestinationOut || m == BlendMode::Xor || m == BlendMode::Destination;
    };
    size_t i = 0;
    while (i < ops_.size())
    {
        const int clip_id = ops_[i]->clip;
        size_t    j    = i;
        while (j < ops_.size() && ops_[j]->clip == clip_id)
            ++j;
        const bool clipped = clip_id >= 0 && (size_t)clip_id < clips_.size();
        if (clipped)
            mask(clip_id);
        int group = -1;
        for (size_t k = i; k < j; ++k)
        {
            Op& op = *ops_[k];
            if (clipped && keeps_where_empty(op.blend))
            {
                if (group >= 0)
                {
                    through_mask(group, clip_id, BlendMode::Normal);
                    group = -1;
                }
                const BlendMode bm = op.blend;
                op.blend = BlendMode::Normal;
                const int one = dl.begin_layer(box);
                draw_op(op);
                op.blend = bm;
                through_mask(one, clip_id, bm);
                continue;
            }
            if (clipped && group < 0)
                group = dl.begin_layer(box);
            draw_op(op);
        }
        if (group >= 0)
            through_mask(group, clip_id, BlendMode::Normal);
        i = j;
    }
}

//-----------------------------------------------------------------------------
// Canvas
//-----------------------------------------------------------------------------

Canvas::Canvas() = default;
Canvas::~Canvas() = default;

CanvasContext Canvas::getContext(const std::string& /*kind*/)
{
    CanvasContext ctx;
    ctx.canvas_ = this;
    ctx.pull();
    return ctx;
}

void Canvas::requestPaint()
{
    dirty_ = true;
    want_next_frame();
}

void Canvas::record(Op&& op)
{
    ops_.push_back(std::unique_ptr<Op>(new Op(std::move(op))));
    // Drawn outside onPaint, from a handler: shown at the next frame.
    if (g_painting != this)
        want_next_frame();
}

namespace {

bool same_path(const PainterPath& a, const PainterPath& b)
{
    const std::vector<PainterPath::Step>& x = a.steps();
    const std::vector<PainterPath::Step>& y = b.steps();
    if (x.size() != y.size())
        return false;
    for (size_t i = 0; i < x.size(); ++i)
    {
        if (x[i].op != y[i].op)
            return false;
        for (int k = 0; k < 6; ++k)
            if (x[i].v[k] != y[i].v[k])
                return false;
    }
    return true;
}

} // namespace

int Canvas::add_clip(const PainterPath& path, FillRule rule)
{
    use_opacity_mask();
    // A clip already in force, written again -- an onPaint that clips each
    // frame and never restores -- leaves the region as it is: the clip in
    // force stays, rather than a new link on its chain. The chain grew by one
    // every frame, and the paint opened a layer for every link (review
    // 2026-11-03).
    for (int k = state_.clip; k >= 0 && (size_t)k < clips_.size(); k = clips_[(size_t)k]->parent)
        if (clips_[(size_t)k]->rule == rule && same_path(clips_[(size_t)k]->path, path))
            return state_.clip;
    std::unique_ptr<Clip> cl(new Clip);
    cl->path   = path;
    cl->rule   = rule;
    cl->parent = state_.clip;
    clips_.push_back(std::move(cl));
    return (int)clips_.size() - 1;
}

void Canvas::clear_all()
{
    ops_.clear();
    // The clips the state still names stay; any other goes with what it clipped.
    if (state_.clip < 0 && stack_.empty())
        clips_.clear();
    want_next_frame();
}

void Canvas::clear_within(int k)
{
    if (k < 0 || (size_t)k >= clips_.size())
        return;
    // An op under clip c drew nothing outside c's region, which is inside k's
    // when k is on c's chain: the clear over all of k erases all of it.
    auto inside = [&](int c) {
        for (; c >= 0 && (size_t)c < clips_.size(); c = clips_[(size_t)c]->parent)
            if (c == k)
                return true;
        return false;
    };
    size_t w = 0;
    for (size_t i = 0; i < ops_.size(); ++i)
        if (!inside(ops_[i]->clip))
        {
            if (w != i)
                ops_[w] = std::move(ops_[i]);
            ++w;
        }
    ops_.resize(w);
}

void Canvas::clear_rect(float left, float top, float w, float h)
{
    CanvasContext ctx = getContext("2d");
    ctx.clearRect(left, top, w, h);
}

Image* Canvas::image_for(const std::string& url)
{
    if (url.empty())
        return nullptr;
    for (auto& p : pictures_)
        if (p->url == url)
            return p->image.get();
    std::unique_ptr<Picture> p(new Picture);
    p->url   = url;
    p->image.reset(new Image());
    p->image->set_source(url);
    Image* im = p->image.get();
    pictures_.push_back(std::move(p));
    want_next_frame();
    return im;
}

void Canvas::loadImage(const std::string& url)
{
    image_for(url);
}

void Canvas::unloadImage(const std::string& url)
{
    for (size_t i = 0; i < pictures_.size(); ++i)
        if (pictures_[i]->url == url)
        {
            pictures_.erase(pictures_.begin() + (std::ptrdiff_t)i);
            return;
        }
}

namespace {

Image* find_picture(const std::vector<std::unique_ptr<Canvas::Picture>>& v, const std::string& url)
{
    for (const auto& p : v)
        if (p->url == url)
        {
            p->image->pixel_size();   // starts the load, if nothing has
            return p->image.get();
        }
    return nullptr;
}

} // namespace

bool Canvas::isImageLoaded(const std::string& url)
{
    Image* im = find_picture(pictures_, url);
    return im && im->status() == 1;
}

bool Canvas::isImageLoading(const std::string& url)
{
    Image* im = find_picture(pictures_, url);
    return im && im->status() == 2;
}

bool Canvas::isImageError(const std::string& url)
{
    Image* im = find_picture(pictures_, url);
    return im && im->status() == 3;
}

int Canvas::requestAnimationFrame(void (*fn)(void*, const Ctx&, double), void* ctx)
{
    if (!fn)
        return 0;
    const int id = next_frame_id_++;
    frames_.push_back(Frame{ id, fn, ctx });
    want_next_frame();
    return id;
}

void Canvas::cancelRequestAnimationFrame(int id)
{
    for (size_t i = 0; i < frames_.size(); ++i)
        if (frames_[i].id == id)
        {
            frames_.erase(frames_.begin() + (std::ptrdiff_t)i);
            return;
        }
}

CanvasImageData Canvas::pixels(int sx, int sy, int w, int h)
{
    CanvasImageData d;
    if (w <= 0 || h <= 0)
        return d;
    d.width  = w;
    d.height = h;
    d.data.assign((size_t)w * h * 4, 0);
    // The list drawn again, one pixel a dp, into a texture of its own and read
    // back (slow, and synchronous, as Context2D's own is).
    DrawList dl;
    dl.begin(ClipRect{ 0.0f, 0.0f, (float)w, (float)h });
    Ctx c = last_ctx_;
    c.dl    = &dl;
    c.scale = 1.0f;
    draw_ops(dl, c, Vec2(-(float)sx, -(float)sy), 1.0f, false);
    std::vector<uint8_t> rgba;
    if (!gpu::render_to_rgba(dl, w, h, rgba) || rgba.size() < (size_t)w * h * 4)
    {
        static bool said = false;
        if (!said)
            fprintf(stderr, "dil: Canvas pixels could not be read back now (inside a Vulkan or Metal frame?)\n");
        said = true;
        return d;
    }
    for (size_t i = 0; i < d.data.size(); ++i)
        d.data[i] = rgba[i];
    return d;
}

// ImageData's values, each 0..255, as the bytes a picture is written from.
static std::vector<uint8_t> to_bytes(const std::vector<int>& values)
{
    std::vector<uint8_t> bytes(values.size());
    for (size_t i = 0; i < values.size(); ++i)
        bytes[i] = (uint8_t)values[i];
    return bytes;
}

std::string Canvas::toDataURL(const std::string& mime)
{
    (void)mime;   // PNG, whatever is asked: what is done for a type it cannot write
    const CanvasImageData d = pixels(0, 0, (int)ceilf(width_dp()), (int)ceilf(height_dp()));
    const std::vector<uint8_t> rgba = to_bytes(d.data);
    const std::vector<uint8_t> png = encode_png(rgba.data(), d.width, d.height);
    return "data:image/png;base64," + base64_encode(std::string(png.begin(), png.end()));
}

bool Canvas::save(const std::string& path)
{
    const CanvasImageData d = pixels(0, 0, (int)ceilf(width_dp()), (int)ceilf(height_dp()));
    const std::vector<uint8_t> rgba = to_bytes(d.data);
    return d.width > 0 && write_image_file(path, rgba.data(), d.width, d.height);
}

void Canvas::paint(const Ctx& c)
{
    if (!c.dl || frame.w <= 0.0f || frame.h <= 0.0f)
        return;
    last_ctx_  = c;
    have_ctx_  = true;
    const float s = c.scale > 0.0f ? c.scale : 1.0f;
    const float w = frame.w / s, h = frame.h / s;
    // A new size is a new, empty bitmap, painted again.
    if (w != last_w_ || h != last_h_)
    {
        if (last_w_ >= 0.0f)
            clear_all();
        dirty_  = true;
        last_w_ = w;
        last_h_ = h;
    }
    last_s_ = s;

    if (dirty_)
    {
        dirty_ = false;
        if (on_paint)
        {
            Canvas* const outer = g_painting;
            g_painting          = this;
            on_paint(paint_ctx);
            g_painting = outer;
        }
        if (on_painted)
            on_painted(painted_ctx);
    }

    // What it holds with a negative z, under what it draws (paint order).
    const bool below = any_below(children);
    if (below)
        paint_kids(c, children, ZPass::Below);

    // On whole pixels, and no more of it than the display shows, as any
    // layer Item::render() opens.
    const int pass = c.dl->begin_layer(
        fit_paint_layer_box(*c.dl, ClipRect{ frame.x, frame.y, frame.x + frame.w, frame.y + frame.h }));
    draw_ops(*c.dl, c, frame.tl(), s, true);
    c.dl->end_layer(pass, EffectParams{}, 1.0f);

    // What is written inside it, over what it drew.
    paint_kids(c, children, below ? ZPass::Above : ZPass::All);
}

void Canvas::tick(const Ctx& c)
{
    ItemContainer::tick(c);
    // requestAnimationFrame: this frame's callbacks, which may ask again.
    if (!frames_.empty())
    {
        std::vector<Frame> run;
        run.swap(frames_);
        // Counted from the program's first frame (review 2026-11-15;
        // dil_canvas.h, frame_origin()).
        for (const Frame& f : run)
            f.fn(f.ctx, c, (c.time - frame_origin()) * 1000.0);
    }
    // Pictures landing: onImageLoaded, and a frame to show what uses them.
    // By index: onImageLoaded may load or unload a picture, which changes the
    // list (review 2026-11-02f).
    for (size_t i = 0; i < pictures_.size(); ++i)
    {
        auto& p = pictures_[i];
        if (p->announced)
            continue;
        p->image->pixel_size();
        const int st = p->image->status();
        if (st == 1 || st == 3)
        {
            p->announced = true;
            if (st == 1 && on_image_loaded)
                on_image_loaded(image_loaded_ctx);
            want_next_frame();
        }
        else
            want_frame_in(0.05);
    }
}

} // namespace dil
