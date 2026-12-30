// DIL - the draw list. See dil_draw.h.
//
// The anti-aliasing is the usual immediate-mode technique, written here: a filled
// shape is a fan over vertices half a pixel inside the outline, ringed by
// quads that fade to transparent half a pixel outside it; a stroke is the same
// idea with two opaque rails and two transparent ones. Sharp corners are kept
// one pixel wide by dividing the averaged corner normal by its own squared
// length, which is what keeps a sharp corner from spiking.
//
// Axis-aligned rectangles with no rounding are deliberately *not* anti-aliased.
// They are what a UI is mostly made of, they usually land on pixel boundaries,
// and a fringe on them would soften every edge on the screen.

#include "dil/render/dil_draw.h"
#include "dil/runtime/dil_trace.h"

#include <math.h>
#include <string.h>

#include <iterator>

namespace dil {
namespace {

// Room for `more` on top of what is there, growing by at least half again: a
// reserve of exactly what one primitive needs would copy the whole buffer on
// every primitive, which made a frame's first build quadratic in its vertices.
template <class T>
void reserve_more(std::vector<T>& v, size_t more)
{
    const size_t want = v.size() + more;
    if (want <= v.capacity())
        return;
    const size_t grown = v.capacity() + v.capacity() / 2;
    v.reserve(want > grown ? want : grown);
}

// Elements of `p` as `f` turns them, read as the vector's insert() and
// assign() read a range: each element is made once, where it goes. Through
// resize() it was zeroed first and written after -- the zeroing was 4% of a
// scrolling frame's work on a phone, and a recording's buffers several times
// that while one was being made.
template <class T, class F>
struct Mapped
{
    using iterator_category = std::random_access_iterator_tag;
    using value_type        = T;
    using difference_type   = std::ptrdiff_t;
    using pointer           = const T*;
    using reference         = T;

    const T* p;
    F        f;

    T         operator*() const { return f(*p); }
    T         operator[](difference_type i) const { return f(p[i]); }
    Mapped&   operator++() { ++p; return *this; }
    Mapped    operator++(int) { Mapped m = *this; ++p; return m; }
    Mapped&   operator--() { --p; return *this; }
    Mapped&   operator+=(difference_type n) { p += n; return *this; }
    Mapped    operator+(difference_type n) const { return Mapped{ p + n, f }; }
    difference_type operator-(const Mapped& o) const { return p - o.p; }
    bool      operator==(const Mapped& o) const { return p == o.p; }
    bool      operator!=(const Mapped& o) const { return p != o.p; }
    bool      operator<(const Mapped& o) const { return p < o.p; }
};

template <class T, class F>
Mapped<T, F> mapped(const T* p, F f) { return Mapped<T, F>{ p, f }; }

// What Mapped applies (assignable, as the vector needs; a capturing lambda is not).
struct MoveBy
{
    Vec2     d;
    DrawVert operator()(const DrawVert& v) const { return DrawVert{ Vec2(v.pos.x + d.x, v.pos.y + d.y), v.uv, v.col }; }
};
struct AddIdx
{
    DrawIdx b;   // unsigned: adding 0u - n takes n away
    DrawIdx operator()(DrawIdx i) const { return (DrawIdx)(i + b); }
};

// A recording's vertices moved by `origin`, and its indices offset by `base`,
// appended: grown once and each element made where it goes, not push_back per
// element -- replays are most of a scrolling frame.
void append_moved(std::vector<DrawVert>& to, const std::vector<DrawVert>& from, Vec2 origin)
{
    reserve_more(to, from.size());
    const MoveBy move{ origin };
    to.insert(to.end(), mapped(from.data(), move), mapped(from.data() + from.size(), move));
}

void append_offset(std::vector<DrawIdx>& to, const DrawIdx* from, uint32_t count, DrawIdx base)
{
    reserve_more(to, count);
    const AddIdx add{ base };
    to.insert(to.end(), mapped(from, add), mapped(from + count, add));
}

} // namespace
} // namespace dil

namespace dil {

namespace {

constexpr float kPi = 3.14159265358979323846f;

#ifndef DIL_SOFT
inline uint32_t col_clear(uint32_t c) { return c & 0x00FFFFFFu; }
#endif
inline bool     invisible(uint32_t c) { return (c & 0xFF000000u) == 0; }

// x * a / 255, rounded, exactly, for bytes.
inline uint32_t mul255(uint32_t x, uint32_t a)
{
    const uint32_t t = x * a + 128u;
    return (t + (t >> 8)) >> 8;
}

// A straight colour with alpha `a` (0..255), premultiplied.
inline uint32_t premul_a(uint32_t c, uint32_t a)
{
    if (a >= 255u)
        return c | 0xFF000000u;
    if (a == 0u)
        return 0u;
    return mul255(c & 0xFFu, a) | (mul255((c >> 8) & 0xFFu, a) << 8) |
           (mul255((c >> 16) & 0xFFu, a) << 16) | (a << 24);
}

// All four channels of a premultiplied colour scaled by `k` (0..1).
inline uint32_t scale_pm(uint32_t c, float k)
{
    const uint32_t m = (uint32_t)(k * 255.0f + 0.5f);
    if (m >= 255u)
        return c;
    return mul255(c & 0xFFu, m) | (mul255((c >> 8) & 0xFFu, m) << 8) |
           (mul255((c >> 16) & 0xFFu, m) << 16) | (mul255(c >> 24, m) << 24);
}

inline void normalize2(float& x, float& y)
{
    const float d2 = x * x + y * y;
    if (d2 > 0.0f)
    {
        const float inv = 1.0f / sqrtf(d2);
        x *= inv;
        y *= inv;
    }
}

// The averaged normal at a corner is shorter than one the sharper the corner
// is, and dividing by its squared length is exactly the lengthening that keeps
// the fringe a pixel wide there. Clamped, so a hairpin does not fly off.
inline void fix_normal2(float& x, float& y)
{
    const float d2 = x * x + y * y;
    if (d2 > 0.000001f)
    {
        float inv = 1.0f / d2;
        if (inv > 100.0f)
            inv = 100.0f;
        x *= inv;
        y *= inv;
    }
}

inline bool same_clip(const ClipRect& a, const ClipRect& b)
{
    return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}

} // namespace

DrawShared& draw_shared()
{
    static DrawShared s;
    return s;
}

//-----------------------------------------------------------------------------
// Transforms
//-----------------------------------------------------------------------------

float Mat2D::length_scale() const
{
    const float det = fabsf(a * d - b * c);
    return det > 0.0f ? sqrtf(det) : 1.0f;
}

Mat2D Mat2D::translate(float dx, float dy)
{
    Mat2D m;
    m.tx = dx;
    m.ty = dy;
    return m;
}

Mat2D Mat2D::scaling(float sx, float sy)
{
    Mat2D m;
    m.a = sx;
    m.d = sy;
    return m;
}

Mat2D Mat2D::rotation(float degrees)
{
    const float r = degrees * (kPi / 180.0f);
    float s = sinf(r), c = cosf(r);
    // A quarter turn is exact (review 2026-11-15d), as a rotation
    // makes it: sinf(pi) is -8.7e-8, not 0, and with that a half turn was not
    // one that keeps a rectangle a rectangle (keeps_rects()) -- a chevron
    // turned 180 or a label turned 90 drew its hairlines through the fringe
    // path, two grey pixels wide where the same thing upright is one sharp
    // one. Within 0.001 of a degree, which is what a Canvas's
    // rotate(Math.PI / 2) comes to after its trip through radians.
    const float q = degrees / 90.0f, n = floorf(q + 0.5f);
    if (fabsf(q - n) < 1.2e-5f && fabsf(n) < 1.0e6f)
    {
        const int k = (int)((long long)n & 3);
        s = k == 1 ? 1.0f : k == 3 ? -1.0f : 0.0f;
        c = k == 0 ? 1.0f : k == 2 ? -1.0f : 0.0f;
    }
    Mat2D m;
    m.a = c;  m.c = -s;
    m.b = s;  m.d = c;
    return m;
}

Mat2D Mat2D::around(Vec2 o, const Mat2D& m)
{
    return translate(o.x, o.y) * m * translate(-o.x, -o.y);
}

Mat2D operator*(const Mat2D& o, const Mat2D& i)
{
    Mat2D r;
    r.a  = o.a * i.a + o.c * i.b;
    r.b  = o.b * i.a + o.d * i.b;
    r.c  = o.a * i.c + o.c * i.d;
    r.d  = o.b * i.c + o.d * i.d;
    r.tx = o.a * i.tx + o.c * i.ty + o.tx;
    r.ty = o.b * i.tx + o.d * i.ty + o.ty;
    return r;
}

bool invert(const Mat2D& m, Mat2D& out)
{
    const float det = m.a * m.d - m.b * m.c;
    if (det == 0.0f)
        return false;
    const float inv = 1.0f / det;
    out.a  =  m.d * inv;
    out.b  = -m.b * inv;
    out.c  = -m.c * inv;
    out.d  =  m.a * inv;
    out.tx = (m.c * m.ty - m.d * m.tx) * inv;
    out.ty = (m.b * m.tx - m.a * m.ty) * inv;
    return true;
}

//-----------------------------------------------------------------------------
// Frame, clipping, textures
//-----------------------------------------------------------------------------

//-----------------------------------------------------------------------------
// Shader variants
//-----------------------------------------------------------------------------

namespace {

const VariantShader* g_variants[(int)Variant::Count] = {};

} // namespace

void register_variant_shader(Variant v, const VariantShader* s)
{
    if ((int)v > 0 && (int)v < (int)Variant::Count)
        g_variants[(int)v] = s;
}

const VariantShader* variant_shader(Variant v)
{
    return (int)v > 0 && (int)v < (int)Variant::Count ? g_variants[(int)v] : nullptr;
}

void effect_mesh(const CustomEffect& ce, int w, int h, std::vector<float>& out)
{
    const int   mw = ce.mesh_w < 1 ? 1 : ce.mesh_w, mh = ce.mesh_h < 1 ? 1 : ce.mesh_h;
    const float k  = ce.dp > 0.0f ? 1.0f / ce.dp : 1.0f;
    const float W = (float)w * k, H = (float)h * k;
    out.clear();
    out.reserve((size_t)mw * (size_t)mh * 24);
    auto put = [&](int i, int j) {
        const float u = (float)i / (float)mw, v = (float)j / (float)mh;
        out.push_back(u * W);
        out.push_back(v * H);
        out.push_back(u);
        out.push_back(v);
    };
    for (int j = 0; j < mh; ++j)
        for (int i = 0; i < mw; ++i)
        {
            put(i, j); put(i + 1, j); put(i + 1, j + 1);
            put(i + 1, j + 1); put(i, j + 1); put(i, j);
        }
}

bool backdrop_region(Vec2 p0, Vec2 p1, Vec2 p3, int sx0, int sy0, int sx1, int sy1, int tw, int th,
                     BackdropRegion& r)
{
    const Vec2  p2(p1.x + p3.x - p0.x, p1.y + p3.y - p0.y);
    const float x0 = fminf(fminf(p0.x, p1.x), fminf(p2.x, p3.x));
    const float y0 = fminf(fminf(p0.y, p1.y), fminf(p2.y, p3.y));
    const float x1 = fmaxf(fmaxf(p0.x, p1.x), fmaxf(p2.x, p3.x));
    const float y1 = fmaxf(fmaxf(p0.y, p1.y), fmaxf(p2.y, p3.y));
    int ix0 = (int)floorf(x0), iy0 = (int)floorf(y0), ix1 = (int)ceilf(x1), iy1 = (int)ceilf(y1);
    ix0 = ix0 < sx0 ? sx0 : ix0;
    iy0 = iy0 < sy0 ? sy0 : iy0;
    ix1 = ix1 > sx1 ? sx1 : ix1;
    iy1 = iy1 > sy1 ? sy1 : iy1;
    ix0 = ix0 < 0 ? 0 : ix0;
    iy0 = iy0 < 0 ? 0 : iy0;
    ix1 = ix1 > tw ? tw : ix1;
    iy1 = iy1 > th ? th : iy1;
    if (ix1 <= ix0 || iy1 <= iy0)
        return false;
    r.x = ix0;
    r.y = iy0;
    r.w = ix1 - ix0;
    r.h = iy1 - iy0;
    return true;
}

void backdrop_params(BlendMode m, Vec2 p0, Vec2 p1, Vec2 p3, const BackdropRegion& r, int cw, int ch,
                     bool flip, VariantParams& vp)
{
    // The quad is an affine image of the uv square, so the backdrop's uv is
    // an affine map of the layer's: bd = (P(uv) - r.origin) / copy size.
    const float kx = 1.0f / (float)cw, ky = 1.0f / (float)ch;
    const Vec2  ex(p1.x - p0.x, p1.y - p0.y), ey(p3.x - p0.x, p3.y - p0.y);
    vp = VariantParams{};
    vp.p[0] = (float)(int)m;
    vp.p[4] = ex.x * kx;
    vp.p[5] = ey.x * kx;
    vp.p[8] = (p0.x - (float)r.x) * kx;
    if (!flip)
    {
        vp.p[6] = ex.y * ky;
        vp.p[7] = ey.y * ky;
        vp.p[9] = (p0.y - (float)r.y) * ky;
    }
    else
    {
        // The copy's row 0 is the region's bottom row.
        vp.p[6] = -ex.y * ky;
        vp.p[7] = -ey.y * ky;
        vp.p[9] = ((float)(r.y + r.h) - p0.y) * ky;
    }
}

void DrawList::set_variant(Variant v, const VariantParams* p)
{
    if (v == Variant::None || !p || vparams_.size() >= 32767)
    {
        cur_variant_ = Variant::None;
        cur_vparams_ = -1;
        return;
    }
    // The same numbers as the last ones: the same entry, so what is drawn
    // with them -- one Text after another -- stays in one command.
    if (!vparams_.empty() && memcmp(&vparams_.back(), p, sizeof(VariantParams)) == 0)
    {
        cur_variant_ = v;
        cur_vparams_ = (int16_t)(vparams_.size() - 1);
        return;
    }
    vparams_.push_back(*p);
    cur_variant_ = v;
    cur_vparams_ = (int16_t)(vparams_.size() - 1);
}

void DrawList::remap_uv(DrawIdx from, const Mat2D& m)
{
    Mat2D inv;
    if (xf_flat_)
        inv = Mat2D{};
    else if (!invert(xf_, inv))
        return;
    const Mat2D k = m * inv;
#ifdef DIL_SOFT
    // The items drawn with the variant since it was set have no uv to
    // rewrite: their commands take the map itself, from a device pixel, which
    // the renderer applies per pixel. -2 for a map that is not numbers: drawn
    // as nothing, as below.
    {
        const bool numbers = (k.a + k.b + k.c + k.d + k.tx + k.ty) * 0.0f == 0.0f;
        int16_t    at      = -2;
        for (size_t i = cmds_.size(); i-- > 0;)
        {
            DrawCmd& c = cmds_[i];
            if (c.variant != cur_variant_ || c.vparams != cur_vparams_ || c.uvmap != -1)
                break;
            if (c.kind == ItemKind::Mesh)
                continue;
            if (numbers && at == -2 && uvmaps_.size() < 32767)
            {
                uvmaps_.push_back(k);
                at = (int16_t)(uvmaps_.size() - 1);
            }
            c.uvmap = at;
        }
    }
#endif
    // A map that is not numbers -- a gradient whose line or centre was 0 / 0
    // for a frame: what it would have coloured is drawn as nothing (its
    // triangles folded onto a point) rather than with coordinates that are
    // not numbers (review 2026-11-14; see close_cmd()).
    if (!((k.a + k.b + k.c + k.d + k.tx + k.ty) * 0.0f == 0.0f))
    {
        if (from < vtx_.size())
        {
            const Vec2 at = vtx_[from].pos;
            for (size_t i = from; i < vtx_.size(); ++i)
            {
                vtx_[i].pos = at;
                vtx_[i].uv  = Vec2(0.0f, 0.0f);
            }
        }
        return;
    }
    for (size_t i = from; i < vtx_.size(); ++i)
        vtx_[i].uv = k.map(vtx_[i].pos);
}

namespace {
uint64_t g_list_begins = 0;
} // namespace

uint64_t draw_list_begins() { return g_list_begins; }

void DrawList::begin(ClipRect r)
{
    ++g_list_begins;
    ++serial_;
    sealed_ = false;
    vtx_.clear();
    idx_.clear();
    cmds_.clear();
    clip_stack_.clear();
    tex_stack_.clear();
    path_.clear();
    xf_stack_.clear();
    alpha_stack_.clear();
    passes_.clear();
    pass_stack_.clear();
    layer_xf_stack_.clear();
    shaders_.clear();
    vparams_.clear();
    customs_.clear();
    tags_.clear();
    cur_variant_ = Variant::None;
    cur_vparams_ = -1;
    cur_sampler_ = Sampler::Linear;
    cur_blend_   = BlendMode::Normal;
    blend_stack_.clear();
    xf_ = Mat2D{};
    refresh_transform();
    alpha_      = 1.0f;
    alpha_flat_ = true;
#ifdef DIL_SOFT
    rects_.clear();
    quads_.clear();
    shapes_.clear();
    points_.clear();
    brushes_.clear();
    stops_.clear();
    uvmaps_.clear();
    open_kind_    = ItemKind::Mesh;
    mesh_pending_ = false;
#endif

    clip_stack_.push_back(r);
    tex_stack_.push_back(draw_shared().white_tex);

    // Pass 0 is the screen, and is never drawn back into anything.
    DrawPass screen;
    screen.box = r;
    passes_.push_back(screen);
    pass_stack_.push_back(0);

    DrawCmd c;
    c.clip = r;
    c.tex  = tex_stack_.back();
    cmds_.push_back(c);
}

//-----------------------------------------------------------------------------
// Layers
//-----------------------------------------------------------------------------

int DrawList::add_custom(const CustomEffect& c)
{
    if (customs_.size() >= 32767)
        return -1;
    customs_.push_back(c);
    return (int)customs_.size() - 1;
}

void DrawList::tag_pass(const void* key, int pass)
{
    if (key)
        tags_.push_back({ key, pass });
}

int DrawList::pass_of(const void* key) const
{
    for (const auto& t : tags_)
        if (t.first == key)
            return t.second;
    return -1;
}

int DrawList::begin_layer(ClipRect box, int tex_w, int tex_h, bool mipmap, bool detached, const void* name)
{
    // A layer with nothing inside it is still a layer: whoever asked has an
    // end_layer to call, and giving back the screen would send the subtree
    // straight onto it.
    if (box.x1 <= box.x0) box.x1 = box.x0 + 1.0f;
    if (box.y1 <= box.y0) box.y1 = box.y0 + 1.0f;

    // No backend makes a layer texture past 4096 on a side. A box bigger than
    // that -- a window-sized layer on a 5K display, a large item under a
    // transform -- is drawn scaled into one that size, as layer.textureSize
    // is, rather than into a texture cut short of it and stretched back.
    if (tex_w <= 0 || tex_h <= 0)
    {
        const float bw = box.x1 - box.x0, bh = box.y1 - box.y0;
        if (bw > 4096.0f || bh > 4096.0f)
        {
            tex_w = bw > 4096.0f ? 4096 : (int)ceilf(bw);
            tex_h = bh > 4096.0f ? 4096 : (int)ceilf(bh);
        }
    }

    DrawPass p;
    p.box    = box;
    // One deeper than what holds it -- or, detached, deeper than any layer
    // that is not, so it is drawn first (passes are drawn deepest first).
    p.depth  = (pass_stack_.empty() ? 0 : passes_[(size_t)pass_stack_.back()].depth) + 1 +
               (detached ? 1000 : 0);
    p.tex_w  = tex_w > 0 && tex_h > 0 ? (tex_w > 4096 ? 4096 : tex_w) : 0;
    p.tex_h  = tex_w > 0 && tex_h > 0 ? (tex_h > 4096 ? 4096 : tex_h) : 0;
    p.mipmap = mipmap;
    p.id     = name;

    // layer.textureSize: the subtree drawn under a scale, into the box scaled
    // to the texture's size, so its edges and its clips come out at that
    // resolution rather than being magnified afterwards.
    float kx = 1.0f, ky = 1.0f;
    if (p.tex_w > 0)
    {
        kx = (float)p.tex_w / (box.x1 - box.x0);
        ky = (float)p.tex_h / (box.y1 - box.y0);
        p.back_box = box;
        p.box      = ClipRect{ box.x0 * kx, box.y0 * ky, box.x0 * kx + (float)p.tex_w,
                               box.y0 * ky + (float)p.tex_h };
        box        = p.box;
    }
    passes_.push_back(p);

    const int id = (int)passes_.size() - 1;
    pass_stack_.push_back(id);

    // The subtree starts untransformed, clipped to the layer and fully opaque.
    // The transform and the opacity are applied once, where the layer is drawn
    // back, which is the whole point of drawing it into a texture first.
    layer_xf_stack_.push_back(xf_);
    xf_ = p.tex_w > 0 ? Mat2D::scaling(kx, ky) : Mat2D{};
    refresh_transform();

    clip_stack_.push_back(box);
    alpha_stack_.push_back(alpha_);
    alpha_      = 1.0f;
    alpha_flat_ = true;

    // The next primitive opens a command in the new pass rather than adding to
    // whatever was open in the old one.
    close_cmd();
    DrawCmd c;
    c.clip = box;
    c.tex  = tex_stack_.empty() ? 0 : tex_stack_.back();
    c.pass = id;
    c.idx_offset = (uint32_t)idx_.size();
    cmds_.push_back(c);

    return id;
}

void DrawList::end_layer(int pass, const EffectParams& fx, float alpha, const Mat2D* own,
                         const LayerBack* back)
{
    if (pass <= 0 || pass >= (int)passes_.size())
        return;
    if (pass_stack_.empty() || pass_stack_.back() != pass)
        return;   // nesting the caller got wrong; better to draw nothing odd

    close_cmd();
    pass_stack_.pop_back();
    clip_stack_.pop_back();
    alpha_      = alpha_stack_.back();
    alpha_flat_ = alpha_ >= 1.0f;
    alpha_stack_.pop_back();
    xf_ = layer_xf_stack_.back();
    layer_xf_stack_.pop_back();
    refresh_transform();

    // A blur is two passes over the same pixels, so it wants a scratch texture
    // the same size to hold the first.
    passes_[(size_t)pass].scratch =
        (fx.kind == EffectKind::Blur || fx.kind == EffectKind::Shadow) ? 1 : 0;

    // Grown to the next multiple of 32 pixels on the right and at the bottom.
    // The backend keeps textures by size, so a layer whose size changes a
    // little every frame -- a blur whose radius is animating, an item being
    // resized -- then keeps using the same few instead of allocating new ones.
    // What is drawn is not moved: the extra is transparent. Not for a
    // ShaderEffect, whose dil_TexCoord0 has to span the item exactly, nor a
    // layer with a texture size of its own, whose box maps onto all of it,
    // nor one drawn back over another rectangle (layer.sourceRect).
    const bool over = back && !back->over.empty();
    if (fx.kind != EffectKind::Custom && passes_[(size_t)pass].tex_w <= 0 &&
        passes_[(size_t)pass].depth < 1000 && !over)
    {
        ClipRect& bx = passes_[(size_t)pass].box;
        const float w = bx.x1 - bx.x0, h = bx.y1 - bx.y0;
        bx.x1 = bx.x0 + ceilf(w / 32.0f) * 32.0f;
        bx.y1 = bx.y0 + ceilf(h / 32.0f) * 32.0f;
    }

    // The quad that draws it back, in the parent pass. Every layer texture
    // holds the item's top in its first row -- the backend draws layers and
    // effect passes that way round -- so v runs 0 at the top, as
    // dil_TexCoord0 does.
    const ClipRect  b = over                              ? back->over
                      : passes_[(size_t)pass].tex_w > 0 ? passes_[(size_t)pass].back_box
                                                         : passes_[(size_t)pass].box;

    // A blend mode that reads the backdrop is done by the backend over one
    // flat quad: what it copies of the target, and the map from the layer's
    // uv to that copy, come from the quad's corners. Drawn back through a
    // projection (a grid of cells), a rounded clip or an effect of its own
    // (shader variants, which the blend's own shader would replace), the layer
    // is first drawn back as it should be, with no blend, into one more layer
    // around where it lands -- and that one is what is blended.
    if (back && !back->hide && blend_needs_shader(back->blend) &&
        (back->proj || back->round_clip || back->variant != Variant::None))
    {
        Vec2 c[4] = { Vec2(b.x0, b.y0), Vec2(b.x1, b.y0), Vec2(b.x1, b.y1), Vec2(b.x0, b.y1) };
        for (Vec2& p : c)
            p = back->proj ? back->proj->map(p) : own ? own->map(p) : p;
        ClipRect wb{ c[0].x, c[0].y, c[0].x, c[0].y };
        for (const Vec2& p : c)
        {
            wb.x0 = fminf(wb.x0, p.x);
            wb.y0 = fminf(wb.y0, p.y);
            wb.x1 = fmaxf(wb.x1, p.x);
            wb.y1 = fmaxf(wb.y1, p.y);
        }
        wb = ClipRect{ floorf(wb.x0), floorf(wb.y0), ceilf(wb.x1), ceilf(wb.y1) };
        // The layer, and every one drawn into it, a level deeper: drawn
        // before the one around it that reads it.
        for (size_t i = (size_t)pass; i < passes_.size(); ++i)
            ++passes_[i].depth;
        const int wrap = begin_layer(wb);
        LayerBack inner = *back;
        inner.blend     = BlendMode::Normal;
        draw_back(pass, fx, 1.0f, own, &inner, b);
        LayerBack outer;
        outer.blend = back->blend;
        end_layer(wrap, EffectParams{}, alpha, nullptr, &outer);
        return;
    }
    draw_back(pass, fx, alpha, own, back, b);
}

void DrawList::draw_back(int pass, const EffectParams& fx, float alpha, const Mat2D* own, const LayerBack* back,
                         ClipRect b)
{
    const uint32_t  tint = (uint32_t)((alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha))
                                      * 255.0f + 0.5f) * 0x01000000u | 0x00FFFFFFu;

    // Through prim_vtx(), so the transforms in force outside the layer and
    // the item's own turn the whole picture, and the opacity outside it fades
    // it.
    if (own)
        push_transform(*own);

    open_cmd();
#ifdef DIL_SOFT
    mesh_open();   // the command itself, now: it is written to before any vertex
#endif
    DrawCmd& cmd = cmds_.back();
    cmd.tex_pass = pass;
    cmd.effect   = fx;
    cmd.variant  = Variant::None;
    cmd.vparams  = -1;
    cmd.sampler  = back ? back->sampler : Sampler::Linear;
    cmd.blend    = back ? back->blend : BlendMode::Normal;

    // clipRadius: the rounded-rectangle mask, in the layer's own pixels --
    // the box drawn back spans uv 0..1, so a pixel is uv times its size --
    // with the width of one device pixel there for the edge's fade.
    if (back && back->round_clip && vparams_.size() < 32767)
    {
        VariantParams vp;
        vp.p[0]  = back->clip.x0 - b.x0;
        vp.p[1]  = back->clip.y0 - b.y0;
        vp.p[2]  = back->clip.x1 - b.x0;
        vp.p[3]  = back->clip.y1 - b.y0;
        vp.p[4]  = back->radii.tl;
        vp.p[5]  = back->radii.tr;
        vp.p[6]  = back->radii.br;
        vp.p[7]  = back->radii.bl;
        vp.p[8]  = b.x1 - b.x0;
        vp.p[9]  = b.y1 - b.y0;
        // xf_scale_ already holds the item's own transform, pushed above.
        const float k = xf_scale_;
        vp.p[10] = k > 1e-6f ? 1.0f / k : 1.0f;
        vparams_.push_back(vp);
        cmd.variant = Variant::RoundClip;
        cmd.vparams = (int16_t)(vparams_.size() - 1);
    }
    // An effect done as it is drawn back.
    else if (back && back->variant != Variant::None && vparams_.size() < 32767)
    {
        VariantParams vp = back->vp;
        if (back->map_frame)
        {
            const float fw = back->clip.x1 - back->clip.x0, fh = back->clip.y1 - back->clip.y0;
            if (fw > 0.0f && fh > 0.0f)
            {
                vp.p[8]  = (b.x0 - back->clip.x0) / fw;
                vp.p[9]  = (b.y0 - back->clip.y0) / fh;
                vp.p[10] = (b.x1 - b.x0) / fw;
                vp.p[11] = (b.y1 - b.y0) / fh;
            }
        }
        if (back->uv_offset)
        {
            vp.p[4] /= b.x1 - b.x0;
            vp.p[5] /= b.y1 - b.y0;
        }
        vparams_.push_back(vp);
        cmd.variant = back->variant;
        cmd.vparams = (int16_t)(vparams_.size() - 1);
        cmd.tex1    = back->tex1;
    }

    // hideSource: the layer is made for a ShaderEffect and not drawn here.
    // Under a projective map: a grid, each corner placed by the
    // map, so the picture is interpolated over small cells and comes out
    // foreshortened rather than sheared.
    if (back && back->proj && back->grid && !back->hide)
        back->grid(*this, *back->proj, b, tint);
    else if (!back || !back->hide)
    {
        const DrawIdx base = vtx_index();
        prim_reserve(6, 4);
        prim_vtx(Vec2(b.x0, b.y0), Vec2(0.0f, 0.0f), tint);
        prim_vtx(Vec2(b.x1, b.y0), Vec2(1.0f, 0.0f), tint);
        prim_vtx(Vec2(b.x1, b.y1), Vec2(1.0f, 1.0f), tint);
        prim_vtx(Vec2(b.x0, b.y1), Vec2(0.0f, 1.0f), tint);
        idx_.push_back(base);     idx_.push_back(base + 1); idx_.push_back(base + 2);
        idx_.push_back(base + 2); idx_.push_back(base + 3); idx_.push_back(base);
    }
    close_cmd();

    if (own)
        pop_transform();

    // Anything after this goes in a fresh command: the one just written carries
    // a texture that is not the atlas and an effect that is not the next
    // primitive's.
    DrawCmd next;
    next.clip = clip_stack_.empty() ? ClipRect{} : clip_stack_.back();
    next.tex  = tex_stack_.empty() ? 0 : tex_stack_.back();
    next.pass = pass_stack_.empty() ? 0 : pass_stack_.back();
    next.blend = cur_blend_;
    next.idx_offset = (uint32_t)idx_.size();
    cmds_.push_back(next);
}

void DrawList::push_blend(BlendMode m)
{
    blend_stack_.push_back(cur_blend_);
    cur_blend_ = m;
    close_cmd();
}

void DrawList::pop_blend()
{
    if (blend_stack_.empty())
        return;
    cur_blend_ = blend_stack_.back();
    blend_stack_.pop_back();
    close_cmd();
}

int DrawList::add_shader(const char* fragment_source)
{
    if (!fragment_source || !*fragment_source)
        return -1;
    // A frame with hundreds of distinct shaders is a screen doing something
    // else wrong, and the backend compiles each one it has not seen.
    if (shaders_.size() >= 64)
        return -1;
    for (size_t i = 0; i < shaders_.size(); ++i)
        if (shaders_[i] == fragment_source)
            return (int)i;
    shaders_.push_back(fragment_source);
    return (int)shaders_.size() - 1;
}

const char* DrawList::shader(int i) const
{
    if (i < 0 || (size_t)i >= shaders_.size())
        return nullptr;
    return shaders_[(size_t)i].c_str();
}

void DrawList::push_clip(ClipRect r, bool intersect)
{
    if (!xf_flat_)
    {
        // A scissor cannot be turned, so a clip under a rotation becomes the
        // bounding box of the rotated rectangle: nothing outside it is ever
        // shown, and the corners leak. `layer.enabled` is the exact answer.
        const Vec2 c0 = xf_.map(Vec2(r.x0, r.y0));
        const Vec2 c1 = xf_.map(Vec2(r.x1, r.y0));
        const Vec2 c2 = xf_.map(Vec2(r.x1, r.y1));
        const Vec2 c3 = xf_.map(Vec2(r.x0, r.y1));
        r.x0 = fminf(fminf(c0.x, c1.x), fminf(c2.x, c3.x));
        r.y0 = fminf(fminf(c0.y, c1.y), fminf(c2.y, c3.y));
        r.x1 = fmaxf(fmaxf(c0.x, c1.x), fmaxf(c2.x, c3.x));
        r.y1 = fmaxf(fmaxf(c0.y, c1.y), fmaxf(c2.y, c3.y));
    }

    if (intersect && !clip_stack_.empty())
    {
        const ClipRect& p = clip_stack_.back();
        if (r.x0 < p.x0) r.x0 = p.x0;
        if (r.y0 < p.y0) r.y0 = p.y0;
        if (r.x1 > p.x1) r.x1 = p.x1;
        if (r.y1 > p.y1) r.y1 = p.y1;
    }
    if (r.x1 < r.x0) r.x1 = r.x0;
    if (r.y1 < r.y0) r.y1 = r.y0;
    clip_stack_.push_back(r);
}

void DrawList::pop_clip()
{
    if (clip_stack_.size() > 1)
        clip_stack_.pop_back();
}

void DrawList::refresh_transform()
{
    xf_flat_  = xf_.identity();
    xf_scale_ = xf_.length_scale();
}

void DrawList::push_transform(const Mat2D& m)
{
    xf_stack_.push_back(xf_);
    xf_ = xf_ * m;
    refresh_transform();
}

void DrawList::pop_transform()
{
    if (xf_stack_.empty())
        return;
    xf_ = xf_stack_.back();
    xf_stack_.pop_back();
    refresh_transform();
}

void DrawList::push_opacity(float a)
{
    alpha_stack_.push_back(alpha_);
    alpha_ *= (a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a));
    alpha_flat_ = alpha_ >= 1.0f;
}

void DrawList::pop_opacity()
{
    if (alpha_stack_.empty())
        return;
    alpha_ = alpha_stack_.back();
    alpha_stack_.pop_back();
    alpha_flat_ = alpha_ >= 1.0f;
}

float DrawList::aa_size() const
{
    const float s = draw_shared().fringe;
    return xf_scale_ > 0.0f ? s / xf_scale_ : s;
}

void DrawList::prim_vtx(Vec2 pos, Vec2 uv, uint32_t col)
{
#ifdef DIL_SOFT
    if (mesh_pending_)
        mesh_open();
#endif
    if (!xf_flat_)
        pos = xf_.map(pos);
    uint32_t a = (col >> 24) & 0xFFu;
    if (!alpha_flat_)
        a = (uint32_t)((float)a * alpha_ + 0.5f);
    bad_ += (pos.x + pos.y + uv.x + uv.y) * 0.0f;   // NaN once any is not a number: see close_cmd()
    vtx_.push_back(DrawVert{ pos, uv, premul_a(col, a) });
}

void DrawList::prim_vtx_pm(Vec2 pos, Vec2 uv, uint32_t col)
{
#ifdef DIL_SOFT
    if (mesh_pending_)
        mesh_open();
#endif
    if (!xf_flat_)
        pos = xf_.map(pos);
    if (!alpha_flat_)
        col = scale_pm(col, alpha_);
    bad_ += (pos.x + pos.y + uv.x + uv.y) * 0.0f;
    vtx_.push_back(DrawVert{ pos, uv, col });
}

void DrawList::push_texture(TextureId t)
{
    tex_stack_.push_back(t);
}

void DrawList::pop_texture()
{
    if (tex_stack_.size() > 1)
        tex_stack_.pop_back();
}

#ifndef DIL_SOFT   // a build with DIL_SOFT: dil_draw_items.inc, to the end of the recordings
void DrawList::open_cmd()
{
    // Where this primitive's vertices and indices begin, for close_cmd().
    open_vtx_ = vtx_.size();
    open_idx_ = idx_.size();
    open_     = true;
    bad_      = 0.0f;
    const ClipRect  c = clip_stack_.empty() ? ClipRect{} : clip_stack_.back();
    const TextureId t = tex_stack_.empty() ? 0 : tex_stack_.back();
    const int       p = pass_stack_.empty() ? 0 : pass_stack_.back();

    auto fresh = [&]() {
        DrawCmd n;
        n.clip       = c;
        n.tex        = t;
        n.pass       = p;
        n.variant    = cur_variant_;
        n.vparams    = cur_vparams_;
        n.sampler    = cur_sampler_;
        n.blend      = cur_blend_;
        n.stencil    = cur_stencil_;
        n.idx_offset = (uint32_t)idx_.size();
        cmds_.push_back(n);
    };

    if (cmds_.empty() || sealed_)
    {
        sealed_ = false;
        fresh();
        return;
    }

    DrawCmd& b = cmds_.back();
    if (b.elem_count == 0 && b.tex_pass < 0)
    {
        // Nothing has been written into it yet, so it can simply become the
        // command that is wanted. This is also what makes a push/pop pair with
        // no drawing between it cost nothing. Not a command that draws a layer
        // back: that one has its texture and its effect and is not to be
        // repurposed, however empty it looks before its quad is written.
        b.clip       = c;
        b.tex        = t;
        b.pass       = p;
        b.variant    = cur_variant_;
        b.vparams    = cur_vparams_;
        b.sampler    = cur_sampler_;
        b.blend      = cur_blend_;
        b.stencil    = cur_stencil_;
        b.idx_offset = (uint32_t)idx_.size();
        return;
    }
    if (b.tex_pass < 0 && !b.effect.any() && same_clip(b.clip, c) &&
        b.tex == t && b.pass == p && b.variant == cur_variant_ && b.vparams == cur_vparams_ &&
        b.sampler == cur_sampler_ && b.blend == cur_blend_ && b.stencil == cur_stencil_)
        return;

    fresh();
}

void DrawList::close_cmd()
{
    // Review 2026-11-14: a primitive one of whose vertices is not a number --
    // a radius, a gradient's line or a letter spacing that was 0 / 0 for a
    // frame, a canvas coordinate of 1e30 whose arithmetic overflowed -- is
    // left out whole. What a backend does with a NaN position is its own
    // affair (most drop the triangle, none has to), and a recording would
    // have kept it for the frames after. prim_vtx() sums the test, so this is
    // one compare a primitive.
    if (open_ && !(bad_ == 0.0f) && open_vtx_ <= vtx_.size() && open_idx_ <= idx_.size())
    {
        vtx_.resize(open_vtx_);
        idx_.resize(open_idx_);
    }
    open_ = false;
    bad_  = 0.0f;
    DrawCmd& b = cmds_.back();
    b.elem_count = (uint32_t)idx_.size() - b.idx_offset;
}
#endif   // !DIL_SOFT

//-----------------------------------------------------------------------------
// Recordings
//-----------------------------------------------------------------------------

namespace {

// The clip a recording is painted under: nothing a screen draws reaches it.
constexpr float kOpen = 1.0e9f;

bool open_clip(const ClipRect& c)
{
    return c.x0 <= -kOpen && c.y0 <= -kOpen && c.x1 >= kOpen && c.y1 >= kOpen;
}

} // namespace

#ifndef DIL_SOFT
RecordMark DrawList::record_begin()
{
    close_cmd();
    RecordMark m;
    m.vtx     = vtx_.size();
    m.idx     = idx_.size();
    m.cmds    = cmds_.size();
    m.passes  = passes_.size();
    m.shaders = shaders_.size();
    m.vparams = vparams_.size();
    m.customs = customs_.size();
    m.last    = cmds_.back();
    m.sealed  = sealed_;
    // Straight onto the stack, not through push_clip(): under a transform
    // that would move the open rectangle, and then it no longer reads as open
    // (open_clip()) -- a nested recording made under a translation (a
    // Shape's mesh, a Text's quads) kept it as a clip of its own.
    clip_stack_.push_back(ClipRect{ -kOpen, -kOpen, kOpen, kOpen });
    return m;
}

bool DrawList::record_end(const RecordMark& m, Vec2 origin, DrawRecording& out)
{
    pop_clip();
    close_cmd();

    // A layer or a shader is a pass of its own, which a recording does not
    // carry: the caller paints the subtree again, the ordinary way. So is a
    // variant, but one that replays: its parameters go with its run.
    bool ok = passes_.size() == m.passes && shaders_.size() == m.shaders && customs_.size() == m.customs;

    out.vtx.clear();
    out.idx.clear();
    out.runs.clear();
    out.vps.clear();
    if (ok)
    {
        for (size_t k = m.cmds - 1; k < cmds_.size() && ok; ++k)
        {
            const DrawCmd& d = cmds_[k];
            const size_t from = d.idx_offset > m.idx ? d.idx_offset : m.idx;
            const size_t to   = (size_t)d.idx_offset + d.elem_count;
            if (to <= from)
                continue;
            const bool kept_variant = d.variant != Variant::None && variant_replays(d.variant) &&
                                      d.vparams >= 0 && (size_t)d.vparams < vparams_.size() &&
                                      out.vps.size() < 32767;
            if (d.tex_pass >= 0 || d.effect.any() || d.pass != m.last.pass ||
                (d.variant != Variant::None && !kept_variant))
            {
                ok = false;
                break;
            }
            DrawRecording::Run r;
            r.own_clip = !open_clip(d.clip);
            r.clip     = r.own_clip ? ClipRect{ d.clip.x0 - origin.x, d.clip.y0 - origin.y,
                                                d.clip.x1 - origin.x, d.clip.y1 - origin.y }
                                    : ClipRect{};
            r.tex     = d.tex;
            r.sampler = d.sampler;
            r.blend   = d.blend;
            if (kept_variant)
            {
                r.variant = d.variant;
                r.vp      = (int16_t)out.vps.size();
                out.vps.push_back(vparams_[(size_t)d.vparams]);
            }
            r.count   = (uint32_t)(to - from);
            out.runs.push_back(r);
            // Checked, then each index made where it goes (Mapped above).
            const DrawIdx* in     = idx_.data() + from;
            const DrawIdx  first  = (DrawIdx)m.vtx;
            bool           shared = false;
            for (size_t i = 0, n = to - from; i < n; ++i)
                shared |= in[i] < first;
            if (shared)
            {
                ok = false;   // shares a vertex written before: not ours to take
                break;
            }
            reserve_more(out.idx, to - from);
            const AddIdx rebase{ (DrawIdx)(0u - first) };
            out.idx.insert(out.idx.end(), mapped(in, rebase), mapped(in + (to - from), rebase));
        }
    }
    if (ok)
    {
        const MoveBy unmove{ Vec2(-origin.x, -origin.y) };   // x + -o is x - o, exactly
        out.vtx.assign(mapped(vtx_.data() + m.vtx, unmove), mapped(vtx_.data() + vtx_.size(), unmove));
    }
    else
    {
        out.vtx.clear();
        out.idx.clear();
        out.runs.clear();
        out.vps.clear();
    }

    // As it was before the recording began.
    vtx_.resize(m.vtx);
    idx_.resize(m.idx);
    cmds_.resize(m.cmds);
    cmds_.back() = m.last;
    passes_.resize(m.passes);
    shaders_.resize(m.shaders);
    vparams_.resize(m.vparams);
    customs_.resize(m.customs);
    // What was drawn inside opened commands of its own and cleared the seal;
    // they are gone, so the list is sealed again as it was.
    sealed_ = m.sealed;
    return ok;
}

void DrawList::record_drop(const RecordMark& m)
{
    pop_clip();
    close_cmd();
    const ClipRect around = clip();
    for (size_t k = m.cmds - 1; k < cmds_.size(); ++k)
    {
        // A layer's own pass is clipped in its own coordinates.
        if (cmds_[k].pass != m.last.pass)
            continue;
        if (k + 1 == m.cmds && cmds_[k].idx_offset < m.idx)
        {
            // The command open before the recording keeps its clip for what
            // it held then (drawn under the lifted clip, since the list was
            // being recorded around it). What it holds past the recording's
            // start was joined to it by the recording -- same lifted clip,
            // same state -- and is the recording's, to be clipped as below:
            // left alone, it kept the lifted clip, and the recording around
            // this one then gave it its own, the clip of whatever it was
            // painted under here lost (a scrolled page over its header).
            const uint32_t end = cmds_[k].idx_offset + cmds_[k].elem_count;
            if (end <= m.idx)
                continue;
            // Nothing to narrow (this recording sits in another one, under
            // the same lifted clip): the command stays whole, as painting
            // would have left it.
            const ClipRect& was = cmds_[k].clip;
            if (fmaxf(was.x0, around.x0) == was.x0 && fmaxf(was.y0, around.y0) == was.y0 &&
                fminf(was.x1, around.x1) == was.x1 && fminf(was.y1, around.y1) == was.y1)
                continue;
            DrawCmd tail    = cmds_[k];
            tail.idx_offset = (uint32_t)m.idx;
            tail.elem_count = end - (uint32_t)m.idx;
            cmds_[k].elem_count = (uint32_t)m.idx - cmds_[k].idx_offset;
            cmds_.insert(cmds_.begin() + (std::ptrdiff_t)k + 1, tail);
            ++k;
        }
        DrawCmd& d = cmds_[k];
        const ClipRect c{ fmaxf(d.clip.x0, around.x0), fmaxf(d.clip.y0, around.y0), fminf(d.clip.x1, around.x1),
                          fminf(d.clip.y1, around.y1) };
        d.clip = c.empty() ? ClipRect{} : c;
    }
}

void DrawList::replay(const DrawRecording& r, Vec2 origin)
{
    if (r.runs.empty())
        return;
    const DrawIdx base = (DrawIdx)vtx_.size();
    append_moved(vtx_, r.vtx, origin);

    const ClipRect around = clip();
    size_t at = 0;
    void (*const touch)(TextureId) = draw_shared().touch_texture;
    TextureId touched = 0;
    for (const DrawRecording::Run& run : r.runs)
    {
        if (touch && run.tex != touched)
        {
            touch(run.tex);
            touched = run.tex;
        }
        ClipRect c = around;
        if (run.own_clip)
        {
            c.x0 = fmaxf(c.x0, run.clip.x0 + origin.x);
            c.y0 = fmaxf(c.y0, run.clip.y0 + origin.y);
            c.x1 = fminf(c.x1, run.clip.x1 + origin.x);
            c.y1 = fminf(c.y1, run.clip.y1 + origin.y);
        }
        if (!c.empty())
        {
            clip_stack_.push_back(c);
            tex_stack_.push_back(run.tex);
            const Sampler   was       = cur_sampler_;
            const BlendMode was_blend = cur_blend_;
            cur_sampler_ = run.sampler;
            cur_blend_   = run.blend;
            const Variant was_variant = cur_variant_;
            const int16_t was_vparams = cur_vparams_;
            if (run.variant != Variant::None)
                set_variant(run.variant, &r.vps[(size_t)run.vp]);
            open_cmd();
            append_offset(idx_, r.idx.data() + at, run.count, base);
            close_cmd();
            cur_variant_ = was_variant;
            cur_vparams_ = was_vparams;
            cur_sampler_ = was;
            cur_blend_   = was_blend;
            tex_stack_.pop_back();
            clip_stack_.pop_back();
        }
        at += run.count;
    }
}

namespace {

// A run's clip at `origin`, inside `around`; an empty one as zeros, which every
// backend's scissor takes as nothing.
ClipRect replay_clip(const DrawRecording::Run& run, ClipRect around, Vec2 origin)
{
    ClipRect c = around;
    if (run.own_clip)
    {
        c.x0 = fmaxf(c.x0, run.clip.x0 + origin.x);
        c.y0 = fmaxf(c.y0, run.clip.y0 + origin.y);
        c.x1 = fminf(c.x1, run.clip.x1 + origin.x);
        c.y1 = fminf(c.y1, run.clip.y1 + origin.y);
    }
    return c.empty() ? ClipRect{} : c;
}

} // namespace

DrawList::ReplaySpan DrawList::replay_fixed(const DrawRecording& r, Vec2 origin)
{
    ReplaySpan s;
    s.around = clip();
    if (!cmds_.empty())
        close_cmd();
    s.v0 = vtx_.size();
    s.c0 = cmds_.size();
    const DrawIdx base = (DrawIdx)vtx_.size();
    append_moved(vtx_, r.vtx, origin);
    const int pass = pass_stack_.empty() ? 0 : pass_stack_.back();
    void (*const touch)(TextureId) = draw_shared().touch_texture;
    size_t at = 0;
    for (const DrawRecording::Run& run : r.runs)
    {
        if (touch)
            touch(run.tex);
        DrawCmd n;
        n.clip       = replay_clip(run, s.around, origin);
        n.tex        = run.tex;
        n.pass       = pass;
        n.sampler    = run.sampler;
        n.blend      = run.blend;
        if (run.variant != Variant::None && vparams_.size() < 32767)
        {
            vparams_.push_back(r.vps[(size_t)run.vp]);
            n.variant = run.variant;
            n.vparams = (int16_t)(vparams_.size() - 1);
        }
        n.idx_offset = (uint32_t)idx_.size();
        append_offset(idx_, r.idx.data() + at, run.count, base);
        n.elem_count = run.count;
        cmds_.push_back(n);
        at += run.count;
    }
    s.ncmd  = cmds_.size() - s.c0;
    sealed_ = true;
    return s;
}

void DrawList::move_replayed(const DrawRecording& r, const ReplaySpan& s, Vec2 origin)
{
    if (s.v0 + r.vtx.size() > vtx_.size() || s.c0 + s.ncmd > cmds_.size() || s.ncmd != r.runs.size())
        return;
    for (size_t i = 0; i < r.vtx.size(); ++i)
    {
        const DrawVert& v = r.vtx[i];
        vtx_[s.v0 + i].pos = Vec2(v.pos.x + origin.x, v.pos.y + origin.y);
    }
    for (size_t k = 0; k < s.ncmd; ++k)
        cmds_[s.c0 + k].clip = replay_clip(r.runs[k], s.around, origin);
}

void DrawList::prim_reserve(size_t idx_count, size_t vtx_count)
{
    reserve_more(idx_, idx_count);
    reserve_more(vtx_, vtx_count);
}
#endif   // !DIL_SOFT

namespace {

int segments_for(float radius, float err)
{
    if (err > radius)
        err = radius;
    // Compared as a float before the cast: an infinite radius asks for
    // infinitely many, which as an int is INT_MIN on x86 and INT_MAX on ARM.
    const float want = ceilf(kPi / acosf(1.0f - err / radius));
    if (!(want < 512.0f))
        return 512;
    const int raw = want > 0.0f ? (int)want : 0;
    int n = ((raw + 1) / 2) * 2;      // even, so opposite sides line up
    if (n < 4)   n = 4;
    if (n > 512) n = 512;
    return n;
}

// How far out an arc's inner points go, as a multiple of its radius, so that
// the polygon has the arc's own area: `n` chords of `step` radians whose two
// ends stay on the circle (they meet a rounded rectangle's straight sides).
// With every point on the circle each chord cuts inside it -- r^2 / 2 (step -
// sin step) short each, 2.3 px^2 a corner of radius 8, which drew a rounded
// corner flat and a circle small. Solved from (n - 2) k^2 + 2 k = n step / sin
// step; the chords then straddle the arc, half as far from it at most.
float arc_push(int n, float step)
{
    if (n < 2 || !(step > 1e-4f))
        return 1.0f;
    const float q = step / sinf(step);
    if (n == 2)
        return q;
    const float m = (float)(n - 2);
    return (-1.0f + sqrtf(1.0f + m * (float)n * q)) / m;
}

// The same for a closed circle of chords of `step`, every point moved out.
float ring_push(float step)
{
    return step > 1e-4f ? sqrtf(step / sinf(step)) : 1.0f;
}

// The counts for every radius a UI rounds a corner by, by eighth of a pixel:
// an acosf per corner per frame otherwise. Filled as asked for, and again when
// the error allowed changes.
constexpr int kSegTable = 1024;   // up to 128 px
int16_t       g_seg_table[kSegTable];
float         g_seg_err = -1.0f;

} // namespace

int DrawList::circle_segments(float radius) const
{
    // The error that matters is the one on screen, so a circle inside a scaled
    // item is tessellated for the size it comes out at.
    radius *= xf_scale_;
    if (radius <= 0.0f)
        return 3;
    const float err = draw_shared().circle_max_error;
    if (!(radius * 8.0f < (float)kSegTable))
        return segments_for(radius, err);   // past the table (or not a number)
    const int   q   = (int)(radius * 8.0f);
    if ((float)q != radius * 8.0f)
        return segments_for(radius, err);   // between its steps
    if (g_seg_err != err)
    {
        for (int16_t& v : g_seg_table)
            v = 0;
        g_seg_err = err;
    }
    int16_t& n = g_seg_table[q];
    if (n == 0)
        n = (int16_t)segments_for(radius, err);
    return n;
}

//-----------------------------------------------------------------------------
// Writing vertices directly
//-----------------------------------------------------------------------------

#ifndef DIL_SOFT
void DrawList::prim_rect_uv(Vec2 a, Vec2 b, Vec2 uv_a, Vec2 uv_b, uint32_t col)
{
    const DrawIdx i = vtx_index();
    prim_vtx(Vec2(a.x, a.y), Vec2(uv_a.x, uv_a.y), col);
    prim_vtx(Vec2(b.x, a.y), Vec2(uv_b.x, uv_a.y), col);
    prim_vtx(Vec2(b.x, b.y), Vec2(uv_b.x, uv_b.y), col);
    prim_vtx(Vec2(a.x, b.y), Vec2(uv_a.x, uv_b.y), col);
    idx_.push_back(i);     idx_.push_back(i + 1); idx_.push_back(i + 2);
    idx_.push_back(i);     idx_.push_back(i + 2); idx_.push_back(i + 3);
}
#endif   // !DIL_SOFT

void DrawList::prim_quad_uv(const Vec2 p[4], const Vec2 uv[4], uint32_t col)
{
    const DrawIdx i = vtx_index();
    for (int k = 0; k < 4; ++k)
        prim_vtx(p[k], uv[k], col);
    idx_.push_back(i);     idx_.push_back(i + 1); idx_.push_back(i + 2);
    idx_.push_back(i);     idx_.push_back(i + 2); idx_.push_back(i + 3);
}

//-----------------------------------------------------------------------------
// Filled shapes
//-----------------------------------------------------------------------------

#ifndef DIL_SOFT   // a build with DIL_SOFT: dil_draw_items.inc, down to add_polyline()
namespace {

// The inside of a convex polygon as n - 2 triangles, its i-th corner the
// vertex `first + i * stride`: every other corner cut off, then every other
// one of what is left, until a triangle is.
//
// Not a fan from the first corner, which is what this was (review
// 2026-11-15c): every triangle of a fan reaches from that corner right across
// the shape, so a card as wide as the screen was thirty slivers each as big as
// the card. Each one is hashed into every 32-pixel tile its box covers
// (DamageTracker::frame(), every frame) and binned into every tile it crosses
// by a phone's GPU. Cut this way the triangles of a rounded corner stay in
// their corner and only the last few are large: the same vertices, the same
// number of triangles, the same pixels -- the triangles share whole edges,
// so the rasteriser's fill rule covers each pixel once either way.
void convex_indices(std::vector<DrawIdx>& idx, std::vector<DrawIdx>& ring, DrawIdx first, DrawIdx stride, int n)
{
    if (n < 3)
        return;
    const size_t at = idx.size();
    idx.resize(at + (size_t)(n - 2) * 3);
    DrawIdx* out = idx.data() + at;
    if (n == 3)
    {
        out[0] = first;
        out[1] = first + stride;
        out[2] = first + stride * 2;
        return;
    }
    ring.resize((size_t)n);
    DrawIdx* r = ring.data();
    for (int i = 0; i < n; ++i)
        r[i] = first + stride * (DrawIdx)i;
    int m = n;
    while (m > 3)
    {
        int kept = 0, j = 0;
        for (; j + 2 < m; j += 2)
        {
            *out++    = r[j];
            *out++    = r[j + 1];
            *out++    = r[j + 2];
            r[kept++] = r[j];
        }
        if (j + 2 == m)
        {
            // An even count: the last corner, between the last kept and the first.
            *out++ = r[j];
            *out++ = r[j + 1];
            *out++ = r[0];
        }
        r[kept++] = r[j];
        m = kept;
    }
    if (m == 3)
    {
        *out++ = r[0];
        *out++ = r[1];
        *out++ = r[2];
    }
}

// The ring of quads between two rails of `n` vertices each, closed: rail
// vertex i at `in + i * stride` and `out + i * stride`.
inline void ring_indices(std::vector<DrawIdx>& idx, DrawIdx in, DrawIdx out, DrawIdx stride, int n)
{
    const size_t at = idx.size();
    idx.resize(at + (size_t)n * 6);
    DrawIdx* o = idx.data() + at;
    for (int i0 = n - 1, i1 = 0; i1 < n; i0 = i1++)
    {
        const DrawIdx in0 = in + stride * (DrawIdx)i0, out0 = out + stride * (DrawIdx)i0;
        const DrawIdx in1 = in + stride * (DrawIdx)i1, out1 = out + stride * (DrawIdx)i1;
        o[0] = in1;  o[1] = in0;  o[2] = out0;
        o[3] = out0; o[4] = out1; o[5] = in1;
        o += 6;
    }
}

} // namespace

void DrawList::add_convex_poly_filled(const Vec2* pts, int n, uint32_t col)
{
    if (n < 3 || invisible(col))
        return;

    open_cmd();

    const float    aa   = aa_size() * 0.5f;
    const Vec2     uv   = draw_shared().white_uv;
    const uint32_t colt = col_clear(col);

    // One normal per edge, pointing out of the shape for the clockwise winding
    // (y down) every path here is built with.
    normals_.resize((size_t)n);
    for (int i0 = n - 1, i1 = 0; i1 < n; i0 = i1++)
    {
        const Vec2 d = pts[i1] - pts[i0];
        float nx = d.y, ny = -d.x;
        normalize2(nx, ny);
        normals_[(size_t)i0] = Vec2(nx, ny);
    }

    const DrawIdx base = vtx_index();
    prim_reserve((size_t)(n - 2) * 3 + (size_t)n * 6, (size_t)n * 2);

    // The interior, over the inner ring.
    convex_indices(idx_, ring_, base, 2, n);

    // The ring: an opaque vertex half a pixel in, a clear one half a pixel out.
    for (int i0 = n - 1, i1 = 0; i1 < n; i0 = i1++)
    {
        float dx = (normals_[(size_t)i0].x + normals_[(size_t)i1].x) * 0.5f;
        float dy = (normals_[(size_t)i0].y + normals_[(size_t)i1].y) * 0.5f;
        fix_normal2(dx, dy);
        dx *= aa;
        dy *= aa;

        prim_vtx(Vec2(pts[i1].x - dx, pts[i1].y - dy), uv, col);
        prim_vtx(Vec2(pts[i1].x + dx, pts[i1].y + dy), uv, colt);
    }
    ring_indices(idx_, base, base + 1, 2, n);

    close_cmd();
}

namespace {

inline uint32_t mix_col(uint32_t a, uint32_t b, float t)
{
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    uint32_t out = 0;
    for (int i = 0; i < 4; ++i)
    {
        const float ca = (float)((a >> (i * 8)) & 0xFFu);
        const float cb = (float)((b >> (i * 8)) & 0xFFu);
        out |= (uint32_t)(ca + (cb - ca) * t + 0.5f) << (i * 8);
    }
    return out;
}

// Where a point falls along the axis, 0 at `from` and 1 at `to`.
inline float along(Vec2 p, Vec2 from, Vec2 to)
{
    const float dx = to.x - from.x, dy = to.y - from.y;
    const float len2 = dx * dx + dy * dy;
    if (len2 <= 0.0f)
        return 0.0f;
    return ((p.x - from.x) * dx + (p.y - from.y) * dy) / len2;
}

inline uint32_t pm(uint32_t c) { return premul_a(c, c >> 24); }

// Premultiplied, and between premultiplied stops: a stop
// of `transparent` (black at alpha 0) then fades the colour beside it out
// rather than greying it.
uint32_t gradient_colour(const Gradient& g, float t)
{
    if (g.count == 1)
        return pm(g.stops[0].col);
    if (t <= g.stops[0].at)
        return pm(g.stops[0].col);
    for (int i = 1; i < g.count; ++i)
    {
        if (t > g.stops[i].at)
            continue;
        const float lo = g.stops[i - 1].at, hi = g.stops[i].at;
        const float k  = hi > lo ? (t - lo) / (hi - lo) : 1.0f;
        return mix_col(pm(g.stops[i - 1].col), pm(g.stops[i].col), k);
    }
    return pm(g.stops[g.count - 1].col);
}

// The colour inside the band between stops i-1 and i, from those two stops
// alone: at a hard edge (two stops at one place) gradient_colour() would give
// the band's vertices on the edge the earlier band's colour.
uint32_t band_colour(const Gradient& g, int i, float t)
{
    const float lo = g.stops[i - 1].at, hi = g.stops[i].at;
    float k = hi > lo ? (t - lo) / (hi - lo) : 1.0f;
    k = k < 0.0f ? 0.0f : (k > 1.0f ? 1.0f : k);
    return mix_col(pm(g.stops[i - 1].col), pm(g.stops[i].col), k);
}

// Sutherland-Hodgman against one half-plane, which keeps a convex polygon
// convex. `keep` is the side where along() is at most `edge` when `below`.
void clip_half(const std::vector<Vec2>& in, std::vector<Vec2>& out, Vec2 from, Vec2 to,
               float edge, bool below)
{
    out.clear();
    const size_t n = in.size();
    if (n == 0)
        return;
    auto inside = [&](Vec2 p) {
        const float t = along(p, from, to);
        return below ? t <= edge : t >= edge;
    };
    for (size_t i = 0; i < n; ++i)
    {
        const Vec2 a = in[i], b = in[(i + 1) % n];
        const bool ia = inside(a), ib = inside(b);
        if (ia)
            out.push_back(a);
        if (ia != ib)
        {
            const float ta = along(a, from, to), tb = along(b, from, to);
            const float k  = (tb != ta) ? (edge - ta) / (tb - ta) : 0.0f;
            out.push_back(Vec2(a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k));
        }
    }
}

} // namespace

void DrawList::add_convex_poly_gradient(const Vec2* pts, int n, const Gradient& g,
                                        Vec2 from, Vec2 to)
{
    if (n < 3 || !g.any())
        return;

    open_cmd();

    const float aa = aa_size() * 0.5f;
    const Vec2  uv = draw_shared().white_uv;

    normals_.resize((size_t)n);
    for (int i0 = n - 1, i1 = 0; i1 < n; i0 = i1++)
    {
        const Vec2 d = pts[i1] - pts[i0];
        float nx = d.y, ny = -d.x;
        normalize2(nx, ny);
        normals_[(size_t)i0] = Vec2(nx, ny);
    }

    const DrawIdx base = vtx_index();
    prim_reserve((size_t)(n - 2) * 3 + (size_t)n * 6, (size_t)n * 2);

    convex_indices(idx_, ring_, base, 2, n);

    for (int i0 = n - 1, i1 = 0; i1 < n; i0 = i1++)
    {
        float dx = (normals_[(size_t)i0].x + normals_[(size_t)i1].x) * 0.5f;
        float dy = (normals_[(size_t)i0].y + normals_[(size_t)i1].y) * 0.5f;
        fix_normal2(dx, dy);
        dx *= aa;
        dy *= aa;

        const uint32_t col = gradient_colour(g, along(pts[i1], from, to));
        prim_vtx_pm(Vec2(pts[i1].x - dx, pts[i1].y - dy), uv, col);
        prim_vtx_pm(Vec2(pts[i1].x + dx, pts[i1].y + dy), uv, 0u);
    }
    ring_indices(idx_, base, base + 1, 2, n);

    close_cmd();
}

void DrawList::add_rect_gradient(Vec2 a, Vec2 b, const Gradient& g, Corners r, Vec2 ga, Vec2 gb)
{
    if (!g.any() || b.x <= a.x || b.y <= a.y)
        return;
    if (g.count == 1)
    {
        add_rect_filled(a, b, g.stops[0].col, r);
        return;
    }

    // The axis: a line through the box's centre, long enough that the whole box
    // projects into 0..1 whichever way it points.
    const float rad = g.angle * (kPi / 180.0f);
    const Vec2  dir(sinf(rad), cosf(rad));
    const Vec2  mid((ga.x + gb.x) * 0.5f, (ga.y + gb.y) * 0.5f);
    const float half = fabsf(dir.x) * (gb.x - ga.x) * 0.5f + fabsf(dir.y) * (gb.y - ga.y) * 0.5f;
    const Vec2  from(mid.x - dir.x * half, mid.y - dir.y * half);
    const Vec2  to(mid.x + dir.x * half, mid.y + dir.y * half);

    path_rect(a, b, r);
    // The list's own scratch, so that painting a gradient allocates nothing
    // once the vectors have grown.
    std::vector<Vec2>& poly = grad_poly_;
    poly.swap(path_);
    path_.clear();
    if (poly.size() < 3)
        return;

    // The ring round the outline is coloured at its vertices, and runs
    // straight from one to the next: a side crossing a stop needs a vertex
    // there, or it would fade from corner to corner past the stops between
    // (red, green, red down a box drew its right edge red). Two, a hair
    // either side of it, so a hard edge (two stops at one place) changes
    // colour at it rather than fading over the side.
    {
        std::vector<Vec2>& split = grad_scratch_;
        split.clear();
        const size_t m = poly.size();
        // How far along a side its end's vertex moves when the outline is
        // drawn half a fringe in: half a fringe times the tangent of half the
        // turn there -- all of it at a square corner, next to nothing between
        // two chords of an arc.
        const float hf   = aa_size() * 0.5f;
        auto        unit = [&](size_t i) {
            Vec2 d = poly[(i + 1) % m] - poly[i % m];
            normalize2(d.x, d.y);
            return d;
        };
        auto fold = [hf](Vec2 a, Vec2 b) {
            const float c = a.x * b.x + a.y * b.y, s = fabsf(a.x * b.y - a.y * b.x);
            return c > -0.99f ? hf * s / (1.0f + c) : hf * 200.0f;
        };
        for (size_t i = 0; i < m; ++i)
        {
            const Vec2  p = poly[i], q = poly[(i + 1) % m];
            const float tp = along(p, from, to), tq = along(q, from, to);
            const float len = sqrtf((q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y));
            split.push_back(p);
            if (!(fabsf(tq - tp) > 1e-6f) || len < 0.05f)
                continue;
            // Along the side as 0..1, a hundredth of a pixel each way, in
            // order along it: stops are kept as written, not sorted.
            const float eps = 0.01f / len;
            // Not nearer an end than that end moves along the side when the
            // outline is inset: a vertex there lands past the inset corner,
            // and the inner outline folds back over itself -- a sliver half a
            // pixel wide and as long as the side, filled twice. A gradient at
            // an angle has its first and last stop exactly on two corners of
            // the box, so a hair's breadth from a corner was where every one
            // put a vertex: a darker line down an edge of a translucent one
            // (review 2026-11-15c).
            // Worked out only for a stop within half a fringe of an end --
            // no turn of a rectangle's outline moves a vertex further.
            const float safe = (hf + 0.02f) / len;
            const Vec2  d((q.x - p.x) / len, (q.y - p.y) / len);
            float       lo = -1.0f, hi = -1.0f;
            float       fs[64];
            int         nf = 0;
            for (int s = 0; s < g.count && nf + 2 <= 64; ++s)
            {
                const float u = (g.stops[s].at - tp) / (tq - tp);
                for (float e : { -eps, eps })
                {
                    const float x = u + e;
                    if (!(x > eps && x < 1.0f - eps))
                        continue;
                    if (x < safe)
                    {
                        if (lo < 0.0f)
                            lo = (fold(unit(i + m - 1), d) + 0.02f) / len;
                        if (!(x > lo))
                            continue;
                    }
                    if (x > 1.0f - safe)
                    {
                        if (hi < 0.0f)
                            hi = (fold(d, unit(i + 1)) + 0.02f) / len;
                        if (!(x < 1.0f - hi))
                            continue;
                    }
                    fs[nf++] = x;
                }
            }
            for (int x = 1; x < nf; ++x)
                for (int y = x; y > 0 && fs[y - 1] > fs[y]; --y)
                {
                    const float t = fs[y];
                    fs[y]         = fs[y - 1];
                    fs[y - 1]     = t;
                }
            float last = 0.0f;
            for (int x = 0; x < nf; ++x)
            {
                if (fs[x] - last < eps * 0.5f)
                    continue;   // a stop at the same place as the one before
                last = fs[x];
                split.push_back(Vec2(p.x + (q.x - p.x) * fs[x], p.y + (q.y - p.y) * fs[x]));
            }
        }
        poly.swap(split);
    }
    const int n = (int)poly.size();

    // Half a pixel in and half a pixel out, the way a filled shape is drawn.
    // The interior is then cut into bands with no fringe of its own -- a fringe
    // on an internal cut would show as a seam right across the shape -- and one
    // ring around the whole outline carries the anti-aliasing.
    const float aa = aa_size() * 0.5f;
    const Vec2  uv = draw_shared().white_uv;

    normals_.resize((size_t)n);
    for (int i0 = n - 1, i1 = 0; i1 < n; i0 = i1++)
    {
        const Vec2 d = poly[(size_t)i1] - poly[(size_t)i0];
        float nx = d.y, ny = -d.x;
        normalize2(nx, ny);
        normals_[(size_t)i0] = Vec2(nx, ny);
    }

    std::vector<Vec2>& inner = grad_inner_;
    std::vector<Vec2>& outer = grad_outer_;
    inner.resize((size_t)n);
    outer.resize((size_t)n);
    for (int i0 = n - 1, i1 = 0; i1 < n; i0 = i1++)
    {
        float dx = (normals_[(size_t)i0].x + normals_[(size_t)i1].x) * 0.5f;
        float dy = (normals_[(size_t)i0].y + normals_[(size_t)i1].y) * 0.5f;
        fix_normal2(dx, dy);
        dx *= aa;
        dy *= aa;
        inner[(size_t)i1] = Vec2(poly[(size_t)i1].x - dx, poly[(size_t)i1].y - dy);
        outer[(size_t)i1] = Vec2(poly[(size_t)i1].x + dx, poly[(size_t)i1].y + dy);
    }

    // The interior, band by band: the colour is linear across each one, which
    // is what barycentric interpolation reproduces exactly.
    std::vector<Vec2>& band    = grad_band_;
    std::vector<Vec2>& scratch = grad_scratch_;
    // `stop` is the band's upper stop, or 0 for a band of one flat colour.
    auto fan = [&](const std::vector<Vec2>& p, int stop, uint32_t flat_col) {
        const int m = (int)p.size();
        if (m < 3)
            return;
        open_cmd();
        const DrawIdx base = vtx_index();
        prim_reserve((size_t)(m - 2) * 3, (size_t)m);
        for (int i = 0; i < m; ++i)
            prim_vtx_pm(p[(size_t)i], uv,
                        stop == 0 ? pm(flat_col) : band_colour(g, stop, along(p[(size_t)i], from, to)));
        convex_indices(idx_, ring_, base, 1, m);
        close_cmd();
    };

    for (int i = 1; i < g.count; ++i)
    {
        clip_half(inner, scratch, from, to, g.stops[i - 1].at, false);
        clip_half(scratch, band, from, to, g.stops[i].at, true);
        if (g.stops[i].at > g.stops[i - 1].at)
            fan(band, i, 0);
    }
    if (g.stops[0].at > 0.0f)
    {
        clip_half(inner, band, from, to, g.stops[0].at, true);
        fan(band, 0, g.stops[0].col);
    }
    if (g.stops[g.count - 1].at < 1.0f)
    {
        clip_half(inner, band, from, to, g.stops[g.count - 1].at, false);
        fan(band, 0, g.stops[g.count - 1].col);
    }

    // One ring, so the shape has exactly one anti-aliased edge.
    open_cmd();
    const DrawIdx base = vtx_index();
    prim_reserve((size_t)n * 6, (size_t)n * 2);
    for (int i = 0; i < n; ++i)
    {
        const uint32_t col = gradient_colour(g, along(poly[(size_t)i], from, to));
        prim_vtx_pm(inner[(size_t)i], uv, col);
        prim_vtx_pm(outer[(size_t)i], uv, 0u);
    }
    ring_indices(idx_, base, base + 1, 2, n);
    close_cmd();
}

void DrawList::add_polyline(const Vec2* pts, int n, uint32_t col, bool closed, float thickness)
{
    if (n < 2 || invisible(col))
        return;

    const float aa = aa_size();

    // Thinner than the fringe cannot be drawn by making the opaque core
    // narrower, so it is drawn at one pixel and faded instead -- which is what
    // a half-pixel hairline actually looks like.
    if (thickness < aa)
    {
        const float f = thickness <= 0.0f ? 0.0f : thickness / aa;
        const uint32_t a = (uint32_t)(((col >> 24) & 0xFFu) * f + 0.5f);
        col       = (col & 0x00FFFFFFu) | (a << 24);
        thickness = aa;
        if (invisible(col))
            return;
    }

    open_cmd();

    const Vec2     uv    = draw_shared().white_uv;
    const uint32_t colt  = col_clear(col);
    const int      count = closed ? n : n - 1;   // segments

    normals_.resize((size_t)n);
    for (int i0 = 0; i0 < count; ++i0)
    {
        const int  i1 = (i0 + 1) == n ? 0 : i0 + 1;
        const Vec2 d  = pts[i1] - pts[i0];
        float nx = d.y, ny = -d.x;
        normalize2(nx, ny);
        normals_[(size_t)i0] = Vec2(nx, ny);
    }
    if (!closed)
        normals_[(size_t)n - 1] = normals_[(size_t)n - 2];

    const float half_in = (thickness - aa) * 0.5f;
    const float half_out = half_in + aa;

    const DrawIdx base = vtx_index();
    prim_reserve((size_t)count * 18, (size_t)n * 4);

    for (int i = 0; i < n; ++i)
    {
        // At a joint the two edge normals are averaged; at an end there is only
        // one, which is why normals_ was filled the way it was above.
        const int i_prev = closed ? (i == 0 ? n - 1 : i - 1) : (i == 0 ? 0 : i - 1);
        float dx = (normals_[(size_t)i_prev].x + normals_[(size_t)i].x) * 0.5f;
        float dy = (normals_[(size_t)i_prev].y + normals_[(size_t)i].y) * 0.5f;
        fix_normal2(dx, dy);

        prim_vtx(Vec2(pts[i].x + dx * half_out, pts[i].y + dy * half_out), uv, colt);
        prim_vtx(Vec2(pts[i].x + dx * half_in,  pts[i].y + dy * half_in),  uv, col);
        prim_vtx(Vec2(pts[i].x - dx * half_in,  pts[i].y - dy * half_in),  uv, col);
        prim_vtx(Vec2(pts[i].x - dx * half_out, pts[i].y - dy * half_out), uv, colt);
    }

    for (int s = 0; s < count; ++s)
    {
        const DrawIdx a = base + (DrawIdx)(s * 4);
        const DrawIdx b = base + (DrawIdx)((((s + 1) == n ? 0 : s + 1)) * 4);

        // Three quads: the transparent edge, the opaque core, the other edge.
        static const int q[3][2] = { { 0, 1 }, { 1, 2 }, { 2, 3 } };
        for (int k = 0; k < 3; ++k)
        {
            const DrawIdx a0 = a + (DrawIdx)q[k][0], a1 = a + (DrawIdx)q[k][1];
            const DrawIdx b0 = b + (DrawIdx)q[k][0], b1 = b + (DrawIdx)q[k][1];
            idx_.push_back(a0); idx_.push_back(b0); idx_.push_back(b1);
            idx_.push_back(a0); idx_.push_back(b1); idx_.push_back(a1);
        }
    }

    close_cmd();
}
#else
namespace {
inline uint32_t pm(uint32_t c) { return premul_a(c, c >> 24); }
} // namespace
#endif   // !DIL_SOFT

//-----------------------------------------------------------------------------
// Paths
//-----------------------------------------------------------------------------

void DrawList::path_line_to(Vec2 p)
{
    path_.push_back(p);
}

void DrawList::path_arc_to(Vec2 c, float radius, float a_min, float a_max, int segments)
{
    if (radius <= 0.0f)
    {
        path_.push_back(c);
        return;
    }
    if (segments <= 0)
    {
        // The auto count is for a whole circle; an arc needs its share of it,
        // and at least one segment.
        // Less a hair before rounding up: a quarter turn written `kPi * 1.5f -
        // kPi` is a bit over a quarter in floats, and of a circle of 12 that
        // was 3.0000002 -- four segments for one corner of a rounded
        // rectangle and three for the other three, which no longer mirrored
        // each other (review 2026-11-15c).
        const float span = fabsf(a_max - a_min);
        segments = (int)ceilf((float)circle_segments(radius) * span / (kPi * 2.0f) - 1e-3f);
        if (segments < 1)
            segments = 1;
    }
    reserve_more(path_, (size_t)segments + 1);
    // Turned a step at a time rather than a cosf and a sinf per point: the
    // ends are exact, and what drifts in between stays far under a pixel.
    // The points between the ends sit a little outside the circle
    // (arc_push()), so the arc keeps its area.
    const float step = (a_max - a_min) / (float)segments;
    const float cd = cosf(step), sd = sinf(step);
    const float ri = radius * arc_push(segments, fabsf(step));
    float       cx = cosf(a_min), sy = sinf(a_min);
    path_.push_back(Vec2(c.x + cx * radius, c.y + sy * radius));
    for (int i = 1; i < segments; ++i)
    {
        const float nx = cx * cd - sy * sd;
        sy = sy * cd + cx * sd;
        cx = nx;
        path_.push_back(Vec2(c.x + cx * ri, c.y + sy * ri));
    }
    if (segments > 0)
        path_.push_back(Vec2(c.x + cosf(a_max) * radius, c.y + sinf(a_max) * radius));
}

// each radius on its own, no
// more than half the shorter side. Not CSS's, which shrinks all four by one
// factor when two on a side overrun it: a 110 x 80 box with corners of 45 and
// 5 down one side kept its 45 there, where 40 is right, and a 40-wide one with
// 40 and 10 along the top drew 32 and 8 for 20 and 10.
Corners fit_corners(float w, float h, Corners r)
{
    float m = (w < h ? w : h) * 0.5f;
    m = m > 0.0f ? m : 0.0f;
    auto fit = [m](float v) { return v < 0.0f ? 0.0f : (v > m ? m : v); };
    return Corners(fit(r.tl), fit(r.tr), fit(r.br), fit(r.bl));
}

void premultiply_rgba(const uint8_t* src, size_t n, uint8_t* dst)
{
    for (size_t i = 0; i < n; ++i, src += 4, dst += 4)
    {
        const uint32_t a = src[3];
        if (a == 255u)
        {
            dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2];
        }
        else
        {
            dst[0] = (uint8_t)mul255(src[0], a);
            dst[1] = (uint8_t)mul255(src[1], a);
            dst[2] = (uint8_t)mul255(src[2], a);
        }
        dst[3] = (uint8_t)a;
    }
}

void DrawList::path_rect(Vec2 a, Vec2 b, Corners r)
{
    if (!r.any())
    {
        path_line_to(a);
        path_line_to(Vec2(b.x, a.y));
        path_line_to(b);
        path_line_to(Vec2(a.x, b.y));
        return;
    }

    r = fit_corners(b.x - a.x, b.y - a.y, r);

    // Clockwise from the top-left corner, which is the winding the fringe's
    // outward normals assume.
    const size_t start = path_.size();
    path_arc_to(Vec2(a.x + r.tl, a.y + r.tl), r.tl, kPi,          kPi * 1.5f);
    path_arc_to(Vec2(b.x - r.tr, a.y + r.tr), r.tr, kPi * 1.5f,   kPi * 2.0f);
    path_arc_to(Vec2(b.x - r.br, b.y - r.br), r.br, 0.0f,         kPi * 0.5f);
    path_arc_to(Vec2(a.x + r.bl, b.y - r.bl), r.bl, kPi * 0.5f,   kPi);

    // Where two arcs meet -- a pill, whose radius is half its height --
    // they share a point. A repeated point has no edge to take a normal from,
    // and the fringe then spikes out of the shape, which shows as a line
    // through a translucent fill. Drop the repeats, the closing one included.
    size_t n = start;
    for (size_t i = start; i < path_.size(); ++i)
    {
        if (n > start && fabsf(path_[i].x - path_[n - 1].x) < 1e-3f &&
            fabsf(path_[i].y - path_[n - 1].y) < 1e-3f)
            continue;
        path_[n++] = path_[i];
    }
    while (n > start + 1 && fabsf(path_[n - 1].x - path_[start].x) < 1e-3f &&
           fabsf(path_[n - 1].y - path_[start].y) < 1e-3f)
        --n;
    path_.resize(n);
}

void DrawList::path_bezier_quadratic_to(Vec2 c, Vec2 p, int segments)
{
    if (path_.empty())
        path_.push_back(c);
    const Vec2 p0 = path_.back();
    if (segments <= 0)
        segments = 16;
    for (int i = 1; i <= segments; ++i)
    {
        const float t = (float)i / (float)segments, u = 1.0f - t;
        path_.push_back(Vec2(u * u * p0.x + 2.0f * u * t * c.x + t * t * p.x,
                             u * u * p0.y + 2.0f * u * t * c.y + t * t * p.y));
    }
}

void DrawList::path_bezier_cubic_to(Vec2 c0, Vec2 c1, Vec2 p, int segments)
{
    if (path_.empty())
        path_.push_back(c0);
    const Vec2 p0 = path_.back();
    if (segments <= 0)
        segments = 24;
    for (int i = 1; i <= segments; ++i)
    {
        const float t = (float)i / (float)segments, u = 1.0f - t;
        const float w0 = u * u * u, w1 = 3.0f * u * u * t, w2 = 3.0f * u * t * t, w3 = t * t * t;
        path_.push_back(Vec2(w0 * p0.x + w1 * c0.x + w2 * c1.x + w3 * p.x,
                             w0 * p0.y + w1 * c0.y + w2 * c1.y + w3 * p.y));
    }
}

void DrawList::path_fill_convex(uint32_t col)
{
    add_convex_poly_filled(path_.data(), (int)path_.size(), col);
    path_.clear();
}

void DrawList::path_stroke(uint32_t col, bool closed, float thickness)
{
    add_polyline(path_.data(), (int)path_.size(), col, closed, thickness);
    path_.clear();
}

//-----------------------------------------------------------------------------
// The primitives a screen is made of
//-----------------------------------------------------------------------------

namespace {

// A hard-edged span `lo`..`hi` in device pixels put on whole pixels when it is
// a thin one: see DrawList::add_rect_filled(). A pixel is lit when its centre
// is inside, so a span lights the rows from ceil(lo - .5) up to ceil(hi - .5)
// -- or, where `up` (DrawShared::screen_rows_up: GL's screen, down its
// height), a centre exactly on an edge going to the span that ends there,
// from floor(lo + .5) up to floor(hi + .5). On whole pixels no centre is on
// an edge, and the count is the same everywhere. `keep` < 0 starts on the row
// a box with that low edge starts on, > 0 ends on the row one with that high
// edge ends on.
void whole_rows(float& lo, float& hi, int keep, bool up)
{
    const float t = hi - lo;
    // Under a quarter of a pixel is nothing, or a width that is on its way
    // to nothing (a bar at 0.01%): left to fall between the centres.
    if (!(t < 4.5f) || !(t >= 0.25f))
        return;
    const float n = fmaxf(1.0f, floorf(t + 0.5f));
    float       first;
    if (keep < 0)
        first = up ? floorf(lo + 0.5f) : ceilf(lo - 0.5f);
    else if (keep > 0)
        first = (up ? floorf(hi + 0.5f) : ceilf(hi - 0.5f)) - n;
    else
        first = ceilf((lo + hi) * 0.5f - n * 0.5f - 0.5f);   // the n rows nearest its middle
    lo = first;
    hi = first + n;
}

} // namespace

#ifndef DIL_SOFT
void DrawList::add_rect_filled(Vec2 a, Vec2 b, uint32_t col, Corners r, Flush flush)
{
    if (invisible(col) || b.x <= a.x || b.y <= a.y)
        return;

    if (!r.any() && xf_.keeps_rects())
    {
        // No fringe: see the note at the top of the file. Under a rotation it
        // would be a staircase, so a turned rectangle takes the path below --
        // but not one turned by quarter turns, which is as upright as it was.
        //
        // In device pixels, where a thin one is given its whole rows: the two
        // corners through the transform, which may have swapped the axes (a
        // quarter turn) and turned either over.
        Vec2 d0 = xf_flat_ ? a : xf_.map(a), d1 = xf_flat_ ? b : xf_.map(b);
        const bool swapped = !xf_flat_ && xf_.a == 0.0f && xf_.d == 0.0f;
        int kx = swapped ? flush.y : flush.x, ky = swapped ? flush.x : flush.y;
        if (d0.x > d1.x)
        {
            const float t = d0.x; d0.x = d1.x; d1.x = t;
            kx = -kx;
        }
        if (d0.y > d1.y)
        {
            const float t = d0.y; d0.y = d1.y; d1.y = t;
            ky = -ky;
        }
        whole_rows(d0.x, d1.x, kx, false);
        whole_rows(d0.y, d1.y, ky,
                   draw_shared().screen_rows_up && (pass_stack_.empty() || pass_stack_.back() == 0));

        open_cmd();
        prim_reserve(6, 4);
        const Vec2    uv = draw_shared().white_uv;
        const DrawIdx i  = vtx_index();
        uint32_t      al = (col >> 24) & 0xFFu;
        if (!alpha_flat_)
            al = (uint32_t)((float)al * alpha_ + 0.5f);
        const uint32_t pc = premul_a(col, al);
        bad_ += (d0.x + d0.y + d1.x + d1.y) * 0.0f;   // as prim_vtx() does: see close_cmd()
        vtx_.push_back(DrawVert{ Vec2(d0.x, d0.y), uv, pc });
        vtx_.push_back(DrawVert{ Vec2(d1.x, d0.y), uv, pc });
        vtx_.push_back(DrawVert{ Vec2(d1.x, d1.y), uv, pc });
        vtx_.push_back(DrawVert{ Vec2(d0.x, d1.y), uv, pc });
        idx_.push_back(i);     idx_.push_back(i + 1); idx_.push_back(i + 2);
        idx_.push_back(i);     idx_.push_back(i + 2); idx_.push_back(i + 3);
        close_cmd();
        return;
    }

    path_rect(a, b, r);
    path_fill_convex(col);
}
#endif   // !DIL_SOFT

void DrawList::add_rect(Vec2 a, Vec2 b, uint32_t col, Corners r, float thickness)
{
    if (invisible(col) || thickness <= 0.0f || b.x <= a.x || b.y <= a.y)
        return;

    // The stroke is centred on its path, so a path half a pixel inside the
    // rectangle puts the outer edge of a one-pixel border exactly on it.
    const float h = 0.5f;
    Corners inner = r;
    if (inner.tl > 0.0f) inner.tl -= h;
    if (inner.tr > 0.0f) inner.tr -= h;
    if (inner.br > 0.0f) inner.br -= h;
    if (inner.bl > 0.0f) inner.bl -= h;

    path_rect(Vec2(a.x + h, a.y + h), Vec2(b.x - h, b.y - h), inner);
    path_stroke(col, true, thickness);
}

#ifndef DIL_SOFT
bool DrawList::add_rect_bordered(Vec2 a, Vec2 b, Corners r, float bw, uint32_t fill, uint32_t col)
{
    if (b.x <= a.x || b.y <= a.y)
        return true;
    const float aa = aa_size();
    if (!(bw >= aa))
        return false;
    if (invisible(col))
    {
        add_rect_filled(a, b, fill, r);
        return true;
    }
    // Wider than the box holds: border all through, as the border is held to
    // half the shorter side.
    const float w = b.x - a.x, h = b.y - a.y;
    if (bw * 2.0f >= w || bw * 2.0f >= h)
    {
        add_rect_filled(a, b, col, r);
        return true;
    }

    r = fit_corners(w, h, r);
    const Vec2 ai(a.x + bw, a.y + bw), bi(b.x - bw, b.y - bw);

    // The two outlines, clockwise from the top-left corner, point for point:
    // a corner's arc and the one inside it share a centre once the inner one
    // has a radius, so they share each normal too. An inner radius of none is
    // the inner box's corner, repeated along the outer arc; a square corner
    // is one point each, on the diagonal.
    std::vector<Vec2>& outer = grad_outer_;
    std::vector<Vec2>& inner = grad_inner_;
    // The fill's own edge: the inner outline half a fringe further in.
    std::vector<Vec2>& body_at = grad_band_;
    const float        hf      = aa * 0.5f;
    normals_.clear();
    outer.clear();
    inner.clear();
    body_at.clear();
    struct Corner
    {
        float rad;
        Vec2  out_c, in_c;   // the arcs' centres
        Vec2  out_p, in_p;   // the corner points, for a square one
        float a0;
        Vec2  diag;
    };
    const Corner cs[4] = {
        { r.tl, Vec2(a.x + r.tl, a.y + r.tl), Vec2(ai.x + fmaxf(r.tl - bw, 0.0f), ai.y + fmaxf(r.tl - bw, 0.0f)),
          a, ai, kPi, Vec2(-1.0f, -1.0f) },
        { r.tr, Vec2(b.x - r.tr, a.y + r.tr), Vec2(bi.x - fmaxf(r.tr - bw, 0.0f), ai.y + fmaxf(r.tr - bw, 0.0f)),
          Vec2(b.x, a.y), Vec2(bi.x, ai.y), kPi * 1.5f, Vec2(1.0f, -1.0f) },
        { r.br, Vec2(b.x - r.br, b.y - r.br), Vec2(bi.x - fmaxf(r.br - bw, 0.0f), bi.y - fmaxf(r.br - bw, 0.0f)),
          b, bi, 0.0f, Vec2(1.0f, 1.0f) },
        { r.bl, Vec2(a.x + r.bl, b.y - r.bl), Vec2(ai.x + fmaxf(r.bl - bw, 0.0f), bi.y - fmaxf(r.bl - bw, 0.0f)),
          Vec2(a.x, b.y), Vec2(ai.x, bi.y), kPi * 0.5f, Vec2(-1.0f, 1.0f) },
    };
    for (const Corner& k : cs)
    {
        if (k.rad <= 0.0f)
        {
            outer.push_back(k.out_p);
            inner.push_back(k.in_p);
            normals_.push_back(k.diag);
            body_at.push_back(Vec2(k.in_p.x - k.diag.x * hf, k.in_p.y - k.diag.y * hf));
            continue;
        }
        const float ri = fmaxf(k.rad - bw, 0.0f);
        // An inner arc under half a fringe -- none at all, where the border
        // is as wide as the radius -- has no room to be drawn that much
        // further in: the fill's edge there is the one corner point, as at a
        // square corner. Stepped in along each normal instead, it went round
        // the inner corner the wrong way, a hook half a fringe across that
        // turned over the triangles filling towards it: a translucent fill
        // was blended three times along a line from the first corner to each
        // such one (review 2026-11-15c).
        const bool sharp_in = ri < hf;
        int segs = (int)ceilf((float)circle_segments(k.rad) * 0.25f);
        if (segs < 1)
            segs = 1;
        // The points between the ends a little outside the arcs, as
        // path_arc_to() puts them, so both keep their area.
        const float push = arc_push(segs, kPi * 0.5f / (float)segs);
        for (int j = 0; j <= segs; ++j)
        {
            const float t = k.a0 + kPi * 0.5f * (float)j / (float)segs;
            const Vec2  nv(cosf(t), sinf(t));
            const float m = (j == 0 || j == segs) ? 1.0f : push;
            outer.push_back(Vec2(k.out_c.x + nv.x * k.rad * m, k.out_c.y + nv.y * k.rad * m));
            const Vec2 q(k.in_c.x + nv.x * ri * m, k.in_c.y + nv.y * ri * m);
            inner.push_back(q);
            normals_.push_back(nv);
            body_at.push_back(sharp_in ? Vec2(k.in_p.x - k.diag.x * hf, k.in_p.y - k.diag.y * hf)
                                       : Vec2(q.x - nv.x * hf, q.y - nv.y * hf));
        }
    }

    // Four rails, outside in: clear, the border, the border, and then the
    // fill (or clear, with no fill) -- a fringe at the outer edge, the
    // border's body, and at the inner edge the border turning into the fill.
    open_cmd();
    const int      n    = (int)outer.size();
    const Vec2     uv   = draw_shared().white_uv;
    const uint32_t colt = col_clear(col);
    const bool     body = !invisible(fill);
    const DrawIdx  base = vtx_index();
    prim_reserve((size_t)n * 18 + (body ? (size_t)(n - 2) * 3 : 0), (size_t)n * 4);
    for (int i = 0; i < n; ++i)
    {
        const Vec2 o = outer[(size_t)i], q = inner[(size_t)i], d = normals_[(size_t)i];
        prim_vtx(Vec2(o.x + d.x * hf, o.y + d.y * hf), uv, colt);
        prim_vtx(Vec2(o.x - d.x * hf, o.y - d.y * hf), uv, col);
        prim_vtx(Vec2(q.x + d.x * hf, q.y + d.y * hf), uv, col);
        prim_vtx(body_at[(size_t)i], uv, body ? fill : colt);
    }
    {
        const size_t at = idx_.size();
        idx_.resize(at + (size_t)n * 18);
        DrawIdx* o = idx_.data() + at;
        for (int i0 = n - 1, i1 = 0; i1 < n; i0 = i1++)
        {
            const DrawIdx p0 = base + (DrawIdx)(i0 * 4), p1 = base + (DrawIdx)(i1 * 4);
            for (DrawIdx k = 0; k < 3; ++k)
            {
                o[0] = p0 + k; o[1] = p1 + k;     o[2] = p1 + k + 1;
                o[3] = p0 + k; o[4] = p1 + k + 1; o[5] = p0 + k + 1;
                o += 6;
            }
        }
    }
    if (body)
        convex_indices(idx_, ring_, base + 3, 4, n);
    close_cmd();
    return true;
}
#endif   // !DIL_SOFT

void DrawList::add_line(Vec2 a, Vec2 b, uint32_t col, float thickness)
{
    if (invisible(col))
        return;
    path_line_to(Vec2(a.x + 0.5f, a.y + 0.5f));
    path_line_to(Vec2(b.x + 0.5f, b.y + 0.5f));
    path_stroke(col, false, thickness);
}

void DrawList::add_circle_filled(Vec2 centre, float radius, uint32_t col, int segments)
{
    if (invisible(col) || radius <= 0.0f)
        return;
    if (segments <= 0)
        segments = circle_segments(radius);
    if (segments < 3)
        segments = 3;

    // Every point a little outside the circle, so the polygon has its area
    // (ring_push()).
    const float step = (kPi * 2.0f) / (float)segments;
    const float rr   = radius * ring_push(step);
    reserve_more(path_, (size_t)segments);
    for (int i = 0; i < segments; ++i)
    {
        const float t = step * (float)i;
        path_.push_back(Vec2(centre.x + cosf(t) * rr, centre.y + sinf(t) * rr));
    }
    path_fill_convex(col);
}

void DrawList::add_triangle_filled(Vec2 a, Vec2 b, Vec2 c, uint32_t col)
{
    if (invisible(col))
        return;
    path_line_to(a);
    path_line_to(b);
    path_line_to(c);
    path_fill_convex(col);
}

void DrawList::add_image(TextureId tex, Vec2 a, Vec2 b, Vec2 uv0, Vec2 uv1, uint32_t tint)
{
    if (invisible(tint) || tex == 0)
        return;
    push_texture(tex);
    open_cmd();
    prim_reserve(6, 4);
    prim_rect_uv(a, b, uv0, uv1, tint);
    close_cmd();
    pop_texture();
}

void DrawList::add_image_quad(TextureId tex, const Vec2 p[4], const Vec2 uv[4], uint32_t tint)
{
    if (invisible(tint) || tex == 0)
        return;
    push_texture(tex);
    open_cmd();
    prim_reserve(6, 4);
    prim_quad_uv(p, uv, tint);
    close_cmd();
    pop_texture();
}

//-----------------------------------------------------------------------------
// Texture versions, layer keys
//-----------------------------------------------------------------------------

namespace {

std::vector<uint32_t> g_tex_ver;
uint32_t              g_tex_clock = 0;
bool                  g_tex_quiet = false;

// A 64-bit mix a word at a time: what a key needs (compared with last
// frame's, never stored), several times quicker than FNV a byte at a time.
struct KeyHash
{
    uint64_t h = 0x9E3779B97F4A7C15ull;

    void u(uint64_t v)
    {
        h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 31;
    }
    void f(float v)
    {
        uint32_t b;
        memcpy(&b, &v, sizeof b);
        u(b);
    }
    // A position relative to the layer, to a 64th of a pixel: whole-pixel moves
    // of the layer cancel out exactly, which subtracting floats need not.
    // Rounded by a cast, not lrintf(): that is a call into the C library on
    // MSVC, and two a vertex were most of what a layer's key cost (review
    // 2026-11-15c). A coordinate no int holds goes in as its bits.
    static int32_t q32(float v)
    {
        const float t = v * 64.0f;
        if (!(t > -2.0e9f && t < 2.0e9f))
        {
            int32_t b;
            memcpy(&b, &v, sizeof b);
            return b;
        }
        return (int32_t)(t + (t < 0.0f ? -0.5f : 0.5f));
    }
    void q(float v) { u((uint64_t)(int64_t)q32(v)); }
    void bytes(const void* d, size_t n)
    {
        const unsigned char* s = (const unsigned char*)d;
        while (n >= 8)
        {
            uint64_t w;
            memcpy(&w, s, 8);
            u(w);
            s += 8;
            n -= 8;
        }
        uint64_t w = 0;
        memcpy(&w, s, n);
        u(w ^ ((uint64_t)n << 56));
    }
    // A vertex, folded into one word by independent multiplies before the
    // one mixing round: the damage tracker hashes every triangle on screen
    // each frame, and three rounds a vertex (bytes()) were 8% of a scrolling
    // frame's work on a phone.
    void vert(const DrawVert& v)
    {
        uint64_t p, t;
        memcpy(&p, &v.pos, 8);
        memcpy(&t, &v.uv, 8);
        u((p * 0x9E3779B97F4A7C15ull) ^ ((t ^ ((uint64_t)v.col << 21)) * 0xC2B2AE3D27D4EB4Full));
    }
    // The same for a vertex of a layer: where it is from the layer's corner
    // (`ox`, `oy`), to a 64th of a pixel. One round, where a round each for
    // x, y, u, v and the colour made a layer's key 68 ns a vertex -- 1.4 ms
    // for 20 000 vertices in layers, worked out twice a frame (the damage
    // tracker and the backend), whether or not anything had changed.
    void vert_from(const DrawVert& v, float ox, float oy)
    {
        const uint64_t p = (uint64_t)(uint32_t)q32(v.pos.x - ox) | ((uint64_t)(uint32_t)q32(v.pos.y - oy) << 32);
        uint64_t       t;
        memcpy(&t, &v.uv, 8);
        u((p * 0x9E3779B97F4A7C15ull) ^ ((t ^ ((uint64_t)v.col << 21)) * 0xC2B2AE3D27D4EB4Full));
    }
};

#ifdef DIL_SOFT
// Item `i` of a command of `kind` into `h`, where it is from (ox, oy) to a
// 64th of a pixel as a vertex's is (KeyHash::vert_from()), and the box it
// draws inside (dil_draw_items.inc).
void item_key(const DrawList& dl, ItemKind kind, uint32_t i, KeyHash& h, float ox, float oy, ClipRect& box);
#endif

} // namespace

uint32_t texture_clock() { return g_tex_clock; }

void quiet_texture_notes(bool on) { g_tex_quiet = on; }

void note_texture(TextureId t)
{
    if (g_tex_quiet || t == 0 || t >= (1u << 22))
        return;   // a name past the table: its version stays 0
    if (g_tex_ver.size() <= t)
        g_tex_ver.resize((size_t)t + 1 + 64, 0u);
    if (++g_tex_clock == 0)
        g_tex_clock = 1;
    g_tex_ver[t] = g_tex_clock;
}

uint32_t texture_version(TextureId t)
{
    return t < g_tex_ver.size() ? g_tex_ver[t] : 0u;
}

namespace {

// The plan last worked out (dil_draw.h, LayerPlan), and what it was worked
// out from: `g_plan_fresh` while DamageTracker::frame() left it for the
// backend, which takes it only for the same list, begun no more since, with
// the textures as they were -- another window's list lives at the same
// address, and an atlas page written between the two has another version.
LayerPlan       g_plan;
bool            g_plan_fresh  = false;
const DrawList* g_plan_of     = nullptr;
uint64_t        g_plan_begins = 0;
uint32_t        g_plan_tex    = 0;
size_t          g_plan_sizes[4] = {};

void plan_build(const DrawList& dl)
{
    const std::vector<DrawPass>& passes = dl.passes();
    const std::vector<DrawCmd>&  cmds   = dl.commands();
    LayerPlan&                   p      = g_plan;
    if (p.of_pass.size() < passes.size())
        p.of_pass.resize(passes.size());
    for (size_t i = 0; i < passes.size(); ++i)
        p.of_pass[i].clear();
    p.back_by.assign(passes.size(), -1);
    for (size_t ci = 0; ci < cmds.size(); ++ci)
    {
        const DrawCmd& c = cmds[ci];
        if (c.pass >= 0 && (size_t)c.pass < passes.size())
            p.of_pass[(size_t)c.pass].push_back((int)ci);
        if (c.tex_pass > 0 && (size_t)c.tex_pass < passes.size())
            p.back_by[(size_t)c.tex_pass] = (int)ci;
    }
    // (One pass is the screen alone: no layer, no key but its 0.)
    if (passes.size() > 1)
        layer_keys(dl, p.of_pass, p.back_by, p.key);
    else
        p.key.assign(passes.size(), 0);
    g_plan_of       = &dl;
    g_plan_begins   = draw_list_begins();
    g_plan_tex      = g_tex_clock;
    g_plan_sizes[0] = dl.vertices().size();
    g_plan_sizes[1] = dl.indices().size();
    g_plan_sizes[2] = cmds.size();
    g_plan_sizes[3] = passes.size();
}

} // namespace

LayerPlan& layer_plan(const DrawList& dl)
{
    const bool same = g_plan_fresh && g_plan_of == &dl && g_plan_begins == draw_list_begins() &&
                      g_plan_tex == g_tex_clock && g_plan_sizes[0] == dl.vertices().size() &&
                      g_plan_sizes[1] == dl.indices().size() && g_plan_sizes[2] == dl.commands().size() &&
                      g_plan_sizes[3] == dl.passes().size();
    if (!same)
        plan_build(dl);
    g_plan_fresh = false;   // for one drawing: the list may be written again after it
    const size_t n = dl.passes().size();
    g_plan.made.assign(n, -1);
    g_plan.hit.assign(n, 0);
    pass_levels(dl.passes(), g_plan.levels);
    return g_plan;
}

ClipRect DamageTracker::frame(const DrawList& dl, int fb_w, int fb_h, uint32_t clear, bool& full)
{
    DIL_TRACE("damage");
    const int tw = (fb_w + kTile - 1) / kTile, th = (fb_h + kTile - 1) / kTile;
    full = !have_ || fb_w != w_ || fb_h != h_ || clear != clear_ || tw <= 0 || th <= 0;
    w_     = fb_w;
    h_     = fb_h;
    tw_    = tw;
    th_    = th;
    clear_ = clear;

    // Busy: everything, unhashed (see skip_left_).
    if (!full && skip_left_ > 0)
    {
        --skip_left_;
        stale_ = true;
        const ClipRect all{ 0.0f, 0.0f, (float)fb_w, (float)fb_h };
        for (int i = kHist - 1; i > 0; --i)
        {
            hist_[i]      = hist_[i - 1];
            hist_full_[i] = hist_full_[i - 1];
        }
        hist_[0]      = all;
        hist_full_[0] = false;
        if (hist_n_ < kHist)
            ++hist_n_;
        return all;
    }
    cur_.assign((size_t)(tw > 0 ? tw : 0) * (size_t)(th > 0 ? th : 0), 0x9E3779B97F4A7C15ull);

    // The layers drawn back are part of what is drawn: their keys say what
    // they hold.
    const std::vector<DrawCmd>&  cmds   = dl.commands();
    const std::vector<DrawVert>& vtx    = dl.vertices();
    const std::vector<DrawIdx>&  idx    = dl.indices();
    // (Kept for the backend that draws this list next: layer_plan().)
    plan_build(dl);
    g_plan_fresh = true;
    const std::vector<uint64_t>& keys = g_plan.key;

    const auto lo = [](float p, float q) { return p < q ? p : q; };
    const auto hi = [](float p, float q) { return p > q ? p : q; };
    for (const DrawCmd& c : cmds)
    {
        if (c.pass != 0 || c.elem_count == 0)
            continue;
        // What every triangle of the command is drawn with.
        KeyHash s;
        s.f(c.clip.x0); s.f(c.clip.y0); s.f(c.clip.x1); s.f(c.clip.y1);
        s.u(c.tex);
        s.u(texture_version(c.tex));
        s.u((uint64_t)c.sampler | ((uint64_t)c.blend << 8) | ((uint64_t)c.variant << 16) |
            ((uint64_t)c.stencil << 24));
        if (c.variant != Variant::None && c.vparams >= 0 && (size_t)c.vparams < dl.variant_params().size())
            s.bytes(&dl.variant_params()[(size_t)c.vparams], sizeof(VariantParams));
        if (c.tex_pass > 0 && (size_t)c.tex_pass < keys.size())
            s.u(keys[(size_t)c.tex_pass]);
        if (c.tex1)
        {
            const int sp = dl.pass_of(c.tex1);
            if (sp > 0 && (size_t)sp < keys.size())
                s.u(keys[(size_t)sp]);
        }
        const float cx0 = fmaxf(c.clip.x0, 0.0f), cy0 = fmaxf(c.clip.y0, 0.0f);
        const float cx1 = fminf(c.clip.x1, (float)fb_w), cy1 = fminf(c.clip.y1, (float)fb_h);
        if (cx1 <= cx0 || cy1 <= cy0)
            continue;
#ifdef DIL_SOFT
        if (c.kind != ItemKind::Mesh)
        {
            // An item for a triangle: hashed into the tiles its box covers.
            if (c.uvmap >= 0 && (size_t)c.uvmap < dl.item_uvmaps().size())
                s.bytes(&dl.item_uvmaps()[(size_t)c.uvmap], sizeof(Mat2D));
            s.u((uint64_t)c.kind | ((uint64_t)(uint16_t)c.uvmap << 8));
            for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count; ++k)
            {
                KeyHash t;
                t.h = s.h;
                ClipRect b;
                item_key(dl, c.kind, k, t, 0.0f, 0.0f, b);
                const float x0 = hi(b.x0, cx0), y0 = hi(b.y0, cy0);
                const float x1 = lo(b.x1, cx1), y1 = lo(b.y1, cy1);
                if (!(x1 > x0 && y1 > y0))
                    continue;
                const int tx0 = (int)(x0 / kTile), ty0 = (int)(y0 / kTile);
                const int tx1 = (int)((x1 - 0.001f) / kTile), ty1 = (int)((y1 - 0.001f) / kTile);
                for (int ty = ty0; ty <= ty1 && ty < th; ++ty)
                    for (int tx = tx0; tx <= tx1 && tx < tw; ++tx)
                    {
                        uint64_t& v = cur_[(size_t)ty * (size_t)tw + (size_t)tx];
                        v ^= t.h + 0x9E3779B97F4A7C15ull + (v << 6) + (v >> 2);
                        v *= 0xBF58476D1CE4E5B9ull;
                    }
            }
            continue;
        }
#endif
        for (uint32_t k = c.idx_offset; k + 2 < c.idx_offset + c.elem_count; k += 3)
        {
            const DrawVert& a = vtx[idx[k]];
            const DrawVert& b = vtx[idx[k + 1]];
            const DrawVert& d = vtx[idx[k + 2]];
            // Compared in line: fminf() and fmaxf() are calls into the C
            // library on MSVC, twelve a triangle here (a vertex that is not a
            // number never gets this far: close_cmd()).
            float x0 = lo(lo(a.pos.x, b.pos.x), d.pos.x), x1 = hi(hi(a.pos.x, b.pos.x), d.pos.x);
            float y0 = lo(lo(a.pos.y, b.pos.y), d.pos.y), y1 = hi(hi(a.pos.y, b.pos.y), d.pos.y);
            x0 = hi(x0, cx0); y0 = hi(y0, cy0);
            x1 = lo(x1, cx1); y1 = lo(y1, cy1);
            if (!(x1 > x0 && y1 > y0))
                continue;
            KeyHash t;
            t.h = s.h;
            t.vert(a);
            t.vert(b);
            t.vert(d);
            const int tx0 = (int)(x0 / kTile), ty0 = (int)(y0 / kTile);
            const int tx1 = (int)((x1 - 0.001f) / kTile), ty1 = (int)((y1 - 0.001f) / kTile);
            for (int ty = ty0; ty <= ty1 && ty < th; ++ty)
                for (int tx = tx0; tx <= tx1 && tx < tw; ++tx)
                {
                    uint64_t& v = cur_[(size_t)ty * (size_t)tw + (size_t)tx];
                    v ^= t.h + 0x9E3779B97F4A7C15ull + (v << 6) + (v >> 2);
                    v *= 0xBF58476D1CE4E5B9ull;
                }
        }
    }

    ClipRect out{ 0.0f, 0.0f, 0.0f, 0.0f };
    if (full)
    {
        out    = ClipRect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h };
        stale_ = false;
    }
    else
    {
        int bx0 = tw, by0 = th, bx1 = -1, by1 = -1;
        for (int ty = 0; ty < th; ++ty)
            for (int tx = 0; tx < tw; ++tx)
            {
                const size_t i = (size_t)ty * (size_t)tw + (size_t)tx;
                if (cur_[i] == prev_[i])
                    continue;
                bx0 = tx < bx0 ? tx : bx0;
                by0 = ty < by0 ? ty : by0;
                bx1 = tx > bx1 ? tx : bx1;
                by1 = ty > by1 ? ty : by1;
            }
        if (bx1 >= 0)
            out = ClipRect{ (float)(bx0 * kTile), (float)(by0 * kTile), fminf((float)((bx1 + 1) * kTile), (float)fb_w),
                            fminf((float)((by1 + 1) * kTile), (float)fb_h) };
        if (stale_)
        {
            // Compared with a frame from before the unhashed ones: not to be
            // trusted, so all of it; the next frame compares with this one.
            out    = ClipRect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h };
            stale_ = false;
        }
        else if (!out.empty() && fb_w > 0 && fb_h > 0 &&
                 (out.x1 - out.x0) * (out.y1 - out.y0) >= kBusyShare * (float)fb_w * (float)fb_h)
            skip_left_ = kSkip;
    }
    prev_.swap(cur_);
    have_ = true;

    // The history buffer age reads: newest first.
    for (int i = kHist - 1; i > 0; --i)
    {
        hist_[i]      = hist_[i - 1];
        hist_full_[i] = hist_full_[i - 1];
    }
    hist_[0]      = out;
    hist_full_[0] = full;
    if (hist_n_ < kHist)
        ++hist_n_;
    return out;
}

ClipRect DamageTracker::known(ClipRect changed, bool& full)
{
    // The list was written in place since the last frame(): its plan is no longer its own.
    g_plan_fresh = false;
    full = !have_ || tw_ <= 0 || th_ <= 0;
    ClipRect out{ 0.0f, 0.0f, 0.0f, 0.0f };
    if (full)
        out = ClipRect{ 0.0f, 0.0f, (float)w_, (float)h_ };
    else if (!changed.empty())
    {
        const int tx0 = (int)fmaxf(0.0f, floorf(changed.x0 / kTile));
        const int ty0 = (int)fmaxf(0.0f, floorf(changed.y0 / kTile));
        const int tx1 = (int)fminf((float)(tw_ - 1), floorf((changed.x1 - 0.001f) / kTile));
        const int ty1 = (int)fminf((float)(th_ - 1), floorf((changed.y1 - 0.001f) / kTile));
        if (tx1 >= tx0 && ty1 >= ty0)
        {
            // Forgotten: no hash the next frame() works out equals this.
            for (int ty = ty0; ty <= ty1; ++ty)
                for (int tx = tx0; tx <= tx1; ++tx)
                    prev_[(size_t)ty * (size_t)tw_ + (size_t)tx] = 0;
            out = ClipRect{ (float)(tx0 * kTile), (float)(ty0 * kTile), fminf((float)((tx1 + 1) * kTile), (float)w_),
                            fminf((float)((ty1 + 1) * kTile), (float)h_) };
        }
    }
    for (int i = kHist - 1; i > 0; --i)
    {
        hist_[i]      = hist_[i - 1];
        hist_full_[i] = hist_full_[i - 1];
    }
    hist_[0]      = out;
    hist_full_[0] = full;
    if (hist_n_ < kHist)
        ++hist_n_;
    return out;
}

ClipRect DamageTracker::for_age(int age, bool& full) const
{
    full = age <= 0 || age > hist_n_;
    if (full)
        return ClipRect{ 0.0f, 0.0f, (float)w_, (float)h_ };
    ClipRect u{ 0.0f, 0.0f, 0.0f, 0.0f };
    for (int i = 0; i < age; ++i)
    {
        if (hist_full_[i])
        {
            full = true;
            return ClipRect{ 0.0f, 0.0f, (float)w_, (float)h_ };
        }
        const ClipRect& r = hist_[i];
        if (r.empty())
            continue;
        if (u.empty())
            u = r;
        else
        {
            u.x0 = fminf(u.x0, r.x0);
            u.y0 = fminf(u.y0, r.y0);
            u.x1 = fmaxf(u.x1, r.x1);
            u.y1 = fmaxf(u.y1, r.y1);
        }
    }
    return u;
}

void layer_keys(const DrawList& dl, const std::vector<std::vector<int>>& of_pass,
                const std::vector<int>& back_by, std::vector<uint64_t>& key)
{
    const std::vector<DrawPass>& passes = dl.passes();
    const std::vector<DrawCmd>&  cmds   = dl.commands();
    const std::vector<DrawVert>& vtx    = dl.vertices();
    const std::vector<DrawIdx>&  idx    = dl.indices();
    key.assign(passes.size(), 0);
    static std::vector<int> levels;
    pass_levels(passes, levels);

    for (const int level : levels)
        for (size_t pi = 1; pi < passes.size(); ++pi)
        {
            if (passes[pi].depth != level)
                continue;
            KeyHash         h;
            const ClipRect& bx = passes[pi].box;
            // Its corner's whole pixels are where it is, not what it holds;
            // the fraction is how everything inside lands on the pixels.
            const float ox = floorf(bx.x0), oy = floorf(bx.y0);
            h.f(bx.x0 - ox); h.f(bx.y0 - oy); h.f(bx.x1 - bx.x0); h.f(bx.y1 - bx.y0);
            h.u((uint64_t)passes[pi].tex_w); h.u((uint64_t)passes[pi].tex_h); h.u(passes[pi].mipmap ? 1u : 0u);
            const ClipRect& bb = passes[pi].back_box;
            h.q(bb.x0 - ox); h.q(bb.y0 - oy); h.q(bb.x1 - ox); h.q(bb.y1 - oy);
            if (pi < of_pass.size())
                for (int ci : of_pass[pi])
                {
                    const DrawCmd& c = cmds[(size_t)ci];
                    if (c.elem_count == 0)
                        continue;
                    h.q(c.clip.x0 - ox); h.q(c.clip.y0 - oy); h.q(c.clip.x1 - ox); h.q(c.clip.y1 - oy);
                    h.u(c.tex);
                    h.u(texture_version(c.tex));
                    h.u((uint64_t)c.sampler);
                    h.u((uint64_t)c.blend);
                    // A stencil fill's count, edge and cover draw the same
                    // vertices whichever fill rule they count by.
                    h.u((uint64_t)c.stencil);
                    if (c.tex_pass >= 0 && (size_t)c.tex_pass < key.size())
                        h.u(key[(size_t)c.tex_pass]);
                    if (c.variant != Variant::None)
                    {
                        h.u((uint64_t)c.variant);
                        if (c.vparams >= 0 && (size_t)c.vparams < dl.variant_params().size())
                            h.bytes(&dl.variant_params()[(size_t)c.vparams], sizeof(VariantParams));
                    }
                    // The layer a variant reads second: deeper,
                    // so its key is already worked out.
                    if (c.tex1)
                    {
                        const int sp = dl.pass_of(c.tex1);
                        if (sp > 0 && (size_t)sp < key.size())
                            h.u(key[(size_t)sp]);
                    }
#ifdef DIL_SOFT
                    if (c.kind != ItemKind::Mesh)
                    {
                        h.u(((uint64_t)c.kind << 32) | c.elem_count);
                        if (c.uvmap >= 0 && (size_t)c.uvmap < dl.item_uvmaps().size())
                            h.bytes(&dl.item_uvmaps()[(size_t)c.uvmap], sizeof(Mat2D));
                        ClipRect unused;
                        for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count; ++k)
                            item_key(dl, c.kind, k, h, ox, oy, unused);
                        continue;
                    }
#endif
                    // The vertices once each, and the indices relative to the
                    // first, rather than a vertex hashed for every index.
                    const uint32_t from = c.idx_offset, to = c.idx_offset + c.elem_count;
                    DrawIdx lo = idx[from], hi = idx[from];
                    for (uint32_t k = from; k < to; ++k)
                    {
                        lo = idx[k] < lo ? idx[k] : lo;
                        hi = idx[k] > hi ? idx[k] : hi;
                    }
                    h.u(c.elem_count);
                    // Two indices a round.
                    uint32_t k = from;
                    for (; k + 1 < to; k += 2)
                        h.u((uint64_t)(idx[k] - lo) | ((uint64_t)(idx[k + 1] - lo) << 32));
                    if (k < to)
                        h.u(idx[k] - lo);
                    for (DrawIdx v = lo; v <= hi && v < vtx.size(); ++v)
                        h.vert_from(vtx[v], ox, oy);
                }
            if (pi < back_by.size() && back_by[pi] >= 0)
            {
                const EffectParams& fx = cmds[(size_t)back_by[pi]].effect;
                h.u((uint64_t)fx.kind);
                h.f(fx.radius);
                h.f(fx.offset_x);
                h.f(fx.offset_y);
                h.u(fx.color);
                h.f(fx.amount);
                if (fx.kind == EffectKind::Custom)
                {
                    if (const char* src = dl.shader(fx.program))
                        h.bytes(src, strlen(src));
                    // Its numbers, its textures, and the keys of the layers
                    // it samples: deeper, so already worked out.
                    if (fx.custom >= 0 && (size_t)fx.custom < dl.customs().size())
                    {
                        const CustomEffect& ce = dl.customs()[(size_t)fx.custom];
                        h.bytes(ce.u, sizeof ce.u);
                        for (TextureId t : ce.tex)
                        {
                            h.u(t);
                            h.u(texture_version(t));
                        }
                        h.u((uint64_t)ce.mesh_w);
                        h.u((uint64_t)ce.mesh_h);
                        if (ce.vertex >= 0 && dl.shader(ce.vertex))
                            h.bytes(dl.shader(ce.vertex), strlen(dl.shader(ce.vertex)));
                        for (const void* k : ce.key)
                        {
                            const int sp = k ? dl.pass_of(k) : -1;
                            if (sp > 0 && (size_t)sp < key.size())
                                h.u(key[(size_t)sp]);
                        }
                    }
                }
            }
            key[pi] = h.h;
        }
}

//-----------------------------------------------------------------------------
// The colour under a point
//-----------------------------------------------------------------------------

namespace {

// Premultiplied, as the vertices hold it, 0..1.
struct Pm
{
    float r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f;
};

Pm pm_of(uint32_t c)
{
    return Pm{ (float)(c & 0xFFu) / 255.0f, (float)((c >> 8) & 0xFFu) / 255.0f,
               (float)((c >> 16) & 0xFFu) / 255.0f, (float)(c >> 24) / 255.0f };
}

// `src` over `dst`, both premultiplied: the Normal blend.
void over(Pm& dst, const Pm& src)
{
    const float k = 1.0f - src.a;
    dst.r = src.r + dst.r * k;
    dst.g = src.g + dst.g * k;
    dst.b = src.b + dst.b * k;
    dst.a = src.a + dst.a * k;
}

// The colour triangle (a, b, c) has at `p`, interpolated as the GPU does;
// false when `p` is outside it.
bool triangle_at(Vec2 p, const DrawVert& a, const DrawVert& b, const DrawVert& c, Pm& out)
{
    const float d = (b.pos.y - c.pos.y) * (a.pos.x - c.pos.x) + (c.pos.x - b.pos.x) * (a.pos.y - c.pos.y);
    if (fabsf(d) < 1e-9f)
        return false;
    const float wa = ((b.pos.y - c.pos.y) * (p.x - c.pos.x) + (c.pos.x - b.pos.x) * (p.y - c.pos.y)) / d;
    const float wb = ((c.pos.y - a.pos.y) * (p.x - c.pos.x) + (a.pos.x - c.pos.x) * (p.y - c.pos.y)) / d;
    const float wc = 1.0f - wa - wb;
    if (wa < 0.0f || wb < 0.0f || wc < 0.0f)
        return false;
    const Pm ca = pm_of(a.col), cb = pm_of(b.col), cc = pm_of(c.col);
    out = Pm{ ca.r * wa + cb.r * wb + cc.r * wc, ca.g * wa + cb.g * wb + cc.g * wc,
              ca.b * wa + cb.b * wb + cc.b * wc, ca.a * wa + cb.a * wb + cc.a * wc };
    return true;
}

// A layer drawn back as its own box, unturned and unscaled: its pixels are
// where its subtree drew them, so the point can be looked up inside it as is.
bool drawn_back_flat(const DrawVert& v, const ClipRect& box)
{
    const auto near_ = [](float x, float y) { return fabsf(x - y) < 0.5f; };
    return (near_(v.pos.x, box.x0) || near_(v.pos.x, box.x1)) &&
           (near_(v.pos.y, box.y0) || near_(v.pos.y, box.y1));
}

// What pass `pass` paints at `p`, transparent where it paints nothing.
Pm paint_at(const DrawList& dl, int pass, Vec2 p, int depth)
{
    Pm out;
    if (depth > 8)
        return out;
    const std::vector<DrawPass>& passes = dl.passes();
    const std::vector<DrawVert>& vtx    = dl.vertices();
    const std::vector<DrawIdx>&  idx    = dl.indices();
    const DrawShared&            ds     = draw_shared();
    for (const DrawCmd& c : dl.commands())
    {
        if (c.pass != pass || c.elem_count == 0)
            continue;
        if (p.x < c.clip.x0 || p.x >= c.clip.x1 || p.y < c.clip.y0 || p.y >= c.clip.y1)
            continue;
        if (c.variant != Variant::None || c.blend != BlendMode::Normal || c.stencil != StencilMode::None)
            continue;
#ifdef DIL_SOFT
        // The solid fills as items: plain rectangles, and the inside of a
        // rounded one in one colour (its corners and its border passed over).
        if (c.kind == ItemKind::Rects && c.tex == ds.white_tex)
        {
            for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count; ++k)
            {
                const ItemRect& r = dl.item_rects()[k];
                if (p.x >= r.x0 && p.x < r.x1 && p.y >= r.y0 && p.y < r.y1)
                    over(out, pm_of(r.col));
            }
            continue;
        }
        if (c.kind == ItemKind::Shapes)
        {
            for (uint32_t k = c.idx_offset; k < c.idx_offset + c.elem_count; ++k)
            {
                const ItemShape& s = dl.item_shapes()[k];
                if (s.kind != ItemShape::RoundRect || s.brush >= 0)
                    continue;
                const float in = s.border + fmaxf(fmaxf(s.r[0], s.r[1]), fmaxf(s.r[2], s.r[3]));
                if (p.x >= s.x0 + in && p.x < s.x1 - in && p.y >= s.y0 + in && p.y < s.y1 - in)
                    over(out, pm_of(s.col));
            }
            continue;
        }
        if (c.kind != ItemKind::Mesh)
            continue;
#endif
        const bool layer = c.tex_pass > 0 && (size_t)c.tex_pass < passes.size();
        if (layer && (c.effect.kind != EffectKind::None || passes[(size_t)c.tex_pass].tex_w > 0))
            continue;
        if (!layer && (c.tex_pass >= 0 || c.tex != ds.white_tex))
            continue;
        for (uint32_t k = c.idx_offset; k + 2 < c.idx_offset + c.elem_count; k += 3)
        {
            const DrawVert& a = vtx[idx[k]];
            const DrawVert& b = vtx[idx[k + 1]];
            const DrawVert& d = vtx[idx[k + 2]];
            if (layer)
            {
                const ClipRect& box = passes[(size_t)c.tex_pass].box;
                if (!drawn_back_flat(a, box) || !drawn_back_flat(b, box) || !drawn_back_flat(d, box))
                    continue;
            }
            else
            {
                const Vec2 w = ds.white_uv;
                if (a.uv.x != w.x || a.uv.y != w.y || b.uv.x != w.x || b.uv.y != w.y ||
                    d.uv.x != w.x || d.uv.y != w.y)
                    continue;
            }
            Pm here;
            if (!triangle_at(p, a, b, d, here))
                continue;
            if (layer)
            {
                // `here` is the tint, white at the layer's opacity.
                Pm in = paint_at(dl, c.tex_pass, p, depth + 1);
                in    = Pm{ in.r * here.r, in.g * here.g, in.b * here.b, in.a * here.a };
                over(out, in);
            }
            else
                over(out, here);
        }
    }
    return out;
}

} // namespace

uint32_t solid_color_at(const DrawList& dl, Vec2 p, uint32_t under)
{
    // Off the point by a sliver no shape is drawn at: a quad is two triangles
    // sharing a diagonal, and a point on it would count a translucent fill
    // twice.
    p = Vec2(p.x + 0.0137f, p.y + 0.0291f);
    Pm out = pm_of(under | 0xFF000000u);
    over(out, paint_at(dl, 0, p, 0));
    const auto byte = [](float v) { return (uint32_t)(v <= 0.0f ? 0.0f : v >= 1.0f ? 255.0f : v * 255.0f + 0.5f); };
    return byte(out.r) | (byte(out.g) << 8) | (byte(out.b) << 16) | 0xFF000000u;
}

} // namespace dil

#ifdef DIL_SOFT
#include "dil/render/dil_draw_items.inc"
#endif
