// DIL - the draw list of a build with DIL_SOFT: items in place of triangles.
//
// Included by dil_draw.cpp, at its end, so that it shares that file's helpers;
// see "Items" in dil_draw.h for what an item is. Every function here is the
// one a GPU build compiles from dil_draw.cpp under the same name, asked the
// same thing: where that one writes a mesh, this one writes down what was
// asked for, in device pixels, and dil_soft.cpp draws it.
//
// What stays a mesh is what is written a vertex at a time (prim_vtx()), which
// both builds share: a layer drawn back, dil_path.cpp's fills and strokes, a
// box shadow's quad, a perspective grid.

namespace dil {

namespace {

// A straight colour as an item holds it: premultiplied, faded by `alpha`.
inline uint32_t item_col(uint32_t col, float alpha, bool flat)
{
    uint32_t a = (col >> 24) & 0xFFu;
    if (!flat)
        a = (uint32_t)((float)a * alpha + 0.5f);
    return premul_a(col, a);
}

inline bool numbers(float v) { return v * 0.0f == 0.0f; }

} // namespace

//-----------------------------------------------------------------------------
// Commands
//-----------------------------------------------------------------------------

size_t DrawList::run_size(ItemKind k) const
{
    switch (k)
    {
    case ItemKind::Rects:  return rects_.size();
    case ItemKind::Quads:  return quads_.size();
    case ItemKind::Shapes: return shapes_.size();
    case ItemKind::Mesh:   break;
    }
    return idx_.size();
}

// A primitive of vertices: noted, and made by the first vertex or index
// written (mesh_open()) -- see the note at mesh_pending_.
void DrawList::open_cmd()
{
    open_vtx_     = vtx_.size();
    open_idx_     = idx_.size();
    open_         = true;
    bad_          = 0.0f;
    mesh_pending_ = true;
}

void DrawList::mesh_open()
{
    mesh_pending_ = false;
    open_run(ItemKind::Mesh);
}

// Makes sure the last command is a run of `k` with the clip, texture and
// state in force, starting one if it is not: what open_cmd() is in a GPU
// build, for every kind of item.
void DrawList::open_run(ItemKind k)
{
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
        n.kind       = k;
        n.idx_offset = (uint32_t)run_size(k);
        cmds_.push_back(n);
    };

    if (cmds_.empty() || sealed_)
    {
        sealed_ = false;
        fresh();
        return;
    }

    DrawCmd& b = cmds_.back();
    // A mesh being written counts its indices only when it is closed.
    if (b.kind == ItemKind::Mesh)
        b.elem_count = (uint32_t)idx_.size() - b.idx_offset;
    if (b.elem_count == 0 && b.tex_pass < 0)
    {
        b.clip       = c;
        b.tex        = t;
        b.pass       = p;
        b.variant    = cur_variant_;
        b.vparams    = cur_vparams_;
        b.sampler    = cur_sampler_;
        b.blend      = cur_blend_;
        b.stencil    = cur_stencil_;
        b.kind       = k;
        b.uvmap      = -1;
        b.idx_offset = (uint32_t)run_size(k);
        return;
    }
    if (b.kind == k && b.uvmap == -1 && b.tex_pass < 0 && !b.effect.any() && same_clip(b.clip, c) &&
        b.tex == t && b.pass == p && b.variant == cur_variant_ && b.vparams == cur_vparams_ &&
        b.sampler == cur_sampler_ && b.blend == cur_blend_ && b.stencil == cur_stencil_)
        return;

    fresh();
}

void DrawList::close_cmd()
{
    // As a GPU build's: a primitive with a vertex that is not a number is
    // left out whole.
    if (open_ && !(bad_ == 0.0f) && open_vtx_ <= vtx_.size() && open_idx_ <= idx_.size())
    {
        vtx_.resize(open_vtx_);
        idx_.resize(open_idx_);
    }
    open_         = false;
    bad_          = 0.0f;
    mesh_pending_ = false;
    DrawCmd& b = cmds_.back();
    const size_t n = run_size(b.kind);
    b.elem_count = n > b.idx_offset ? (uint32_t)(n - b.idx_offset) : 0u;
}

// Nothing to make room for: an item is not vertices, and room kept for the
// six indices of every glyph would be memory a small target does not have.
void DrawList::prim_reserve(size_t, size_t) {}

// What an item writer ends with: the run counts it, and a primitive of
// vertices open around it starts a mesh of its own if it writes one after.
#define DIL_ITEM_DONE()                                                                            \
    do                                                                                             \
    {                                                                                              \
        DrawCmd& done_ = cmds_.back();                                                             \
        done_.elem_count = (uint32_t)(run_size(done_.kind) - done_.idx_offset);                    \
        mesh_pending_    = open_;                                                                  \
    } while (0)

//-----------------------------------------------------------------------------
// Rectangles, glyphs and pictures
//-----------------------------------------------------------------------------

bool DrawList::device_box(Vec2 a, Vec2 b, float& x0, float& y0, float& x1, float& y1) const
{
    if (xf_flat_)
    {
        x0 = a.x; y0 = a.y; x1 = b.x; y1 = b.y;
        return true;
    }
    // Moved and scaled evenly, the right way up: a corner's arc stays an arc.
    if (xf_.b != 0.0f || xf_.c != 0.0f || xf_.a != xf_.d || !(xf_.a > 0.0f))
        return false;
    x0 = a.x * xf_.a + xf_.tx;
    y0 = a.y * xf_.d + xf_.ty;
    x1 = b.x * xf_.a + xf_.tx;
    y1 = b.y * xf_.d + xf_.ty;
    return true;
}

void DrawList::add_rect_filled(Vec2 a, Vec2 b, uint32_t col, Corners r, Flush flush)
{
    if (invisible(col) || b.x <= a.x || b.y <= a.y)
        return;
    const uint32_t pc = item_col(col, alpha_, alpha_flat_);
    if (pc == 0u)
        return;

    if (!r.any() && xf_.keeps_rects())
    {
        // Hard edges, and a thin one on whole pixels: as dil_draw.cpp's, to
        // the same corners.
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
        whole_rows(d0.y, d1.y, ky, false);
        if (!numbers(d0.x + d0.y + d1.x + d1.y))
            return;
        open_run(ItemKind::Rects);
        rects_.push_back(ItemRect{ d0.x, d0.y, d1.x, d1.y, pc });
        DIL_ITEM_DONE();
        return;
    }

    ItemShape s;
    if (device_box(a, b, s.x0, s.y0, s.x1, s.y1) && numbers(s.x0 + s.y0 + s.x1 + s.y1))
    {
        const Corners f = fit_corners(b.x - a.x, b.y - a.y, r);
        const float   k = xf_flat_ ? 1.0f : xf_.a;
        s.kind = ItemShape::RoundRect;
        s.col  = pc;
        s.r[0] = f.tl * k; s.r[1] = f.tr * k; s.r[2] = f.br * k; s.r[3] = f.bl * k;
        open_run(ItemKind::Shapes);
        shapes_.push_back(s);
        DIL_ITEM_DONE();
        return;
    }

    path_rect(a, b, r);
    path_fill_convex(col);
}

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
    const float w = b.x - a.x, h = b.y - a.y;
    if (bw * 2.0f >= w || bw * 2.0f >= h)
    {
        add_rect_filled(a, b, col, r);
        return true;
    }

    // Turned or stretched unevenly: not a box the renderer rounds, and the
    // caller fills it and strokes its border, as it does a hairline one.
    ItemShape s;
    if (!device_box(a, b, s.x0, s.y0, s.x1, s.y1))
        return false;
    if (!numbers(s.x0 + s.y0 + s.x1 + s.y1 + bw))
        return true;
    const Corners f = fit_corners(w, h, r);
    const float   k = xf_flat_ ? 1.0f : xf_.a;
    s.kind       = ItemShape::RoundRect;
    s.col        = invisible(fill) ? 0u : item_col(fill, alpha_, alpha_flat_);
    s.r[0] = f.tl * k; s.r[1] = f.tr * k; s.r[2] = f.br * k; s.r[3] = f.bl * k;
    s.border     = bw * k;
    s.border_col = item_col(col, alpha_, alpha_flat_);
    if (s.col == 0u && s.border_col == 0u)
        return true;
    open_run(ItemKind::Shapes);
    shapes_.push_back(s);
    DIL_ITEM_DONE();
    return true;
}

void DrawList::prim_rect_uv(Vec2 a, Vec2 b, Vec2 uv_a, Vec2 uv_b, uint32_t col)
{
    if (xf_flat_ || (xf_.b == 0.0f && xf_.c == 0.0f))
    {
        Vec2 d0 = xf_flat_ ? a : xf_.map(a), d1 = xf_flat_ ? b : xf_.map(b);
        if (d0.x > d1.x)
        {
            float t = d0.x; d0.x = d1.x; d1.x = t;
            t = uv_a.x; uv_a.x = uv_b.x; uv_b.x = t;
        }
        if (d0.y > d1.y)
        {
            float t = d0.y; d0.y = d1.y; d1.y = t;
            t = uv_a.y; uv_a.y = uv_b.y; uv_b.y = t;
        }
        const uint32_t pc = item_col(col, alpha_, alpha_flat_);
        if (pc == 0u || !(d1.x > d0.x) || !(d1.y > d0.y) ||
            !numbers(d0.x + d0.y + d1.x + d1.y + uv_a.x + uv_a.y + uv_b.x + uv_b.y))
            return;
        open_run(ItemKind::Quads);
        quads_.push_back(ItemQuad{ d0.x, d0.y, d1.x, d1.y, uv_a.x, uv_a.y, uv_b.x, uv_b.y, pc });
        DIL_ITEM_DONE();
        return;
    }
    // Turned: two triangles, as a GPU build's.
    const DrawIdx i = vtx_index();
    prim_vtx(Vec2(a.x, a.y), Vec2(uv_a.x, uv_a.y), col);
    prim_vtx(Vec2(b.x, a.y), Vec2(uv_b.x, uv_a.y), col);
    prim_vtx(Vec2(b.x, b.y), Vec2(uv_b.x, uv_b.y), col);
    prim_vtx(Vec2(a.x, b.y), Vec2(uv_a.x, uv_b.y), col);
    idx_.push_back(i);     idx_.push_back(i + 1); idx_.push_back(i + 2);
    idx_.push_back(i);     idx_.push_back(i + 2); idx_.push_back(i + 3);
}

//-----------------------------------------------------------------------------
// Shapes
//-----------------------------------------------------------------------------

int DrawList::add_brush(const Gradient& g, Vec2 from, Vec2 to)
{
    if (!g.any() || brushes_.size() >= 32767)
        return -1;
    // Along the axis in the coordinates being drawn in, t = gx x + gy y + g0;
    // then through the transform in force undone, so the renderer reads it
    // from a device pixel -- exact under any transform, a skew included.
    const float dx = to.x - from.x, dy = to.y - from.y;
    const float len2 = dx * dx + dy * dy;
    float gx = 0.0f, gy = 0.0f, g0 = 0.0f;
    if (len2 > 0.0f)
    {
        gx = dx / len2;
        gy = dy / len2;
        g0 = -(from.x * dx + from.y * dy) / len2;
    }
    ItemBrush br;
    if (xf_flat_)
    {
        br.tx = gx; br.ty = gy; br.t0 = g0;
    }
    else
    {
        Mat2D inv;
        if (!invert(xf_, inv))
            return -1;
        br.tx = gx * inv.a + gy * inv.b;
        br.ty = gx * inv.c + gy * inv.d;
        br.t0 = gx * inv.tx + gy * inv.ty + g0;
    }
    if (!numbers(br.tx + br.ty + br.t0))
        return -1;
    br.first = (uint32_t)stops_.size();
    br.count = (uint32_t)g.count;
    for (int i = 0; i < g.count; ++i)
    {
        uint32_t c = pm(g.stops[i].col);
        if (!alpha_flat_)
            c = scale_pm(c, alpha_);
        stops_.push_back(GradientStop{ g.stops[i].at, c });
    }
    brushes_.push_back(br);
    return (int)brushes_.size() - 1;
}

void DrawList::add_poly_shape(const Vec2* pts, int n, uint32_t col, int brush, bool even_odd)
{
    if (n < 3 || (col == 0u && brush < 0))
        return;
    ItemShape s;
    s.kind     = ItemShape::Poly;
    s.even_odd = even_odd ? 1 : 0;
    s.col   = col;
    s.brush = (int16_t)brush;
    s.first = (uint32_t)points_.size();
    s.count = (uint32_t)n;
    float sum = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const Vec2 p = xf_flat_ ? pts[i] : xf_.map(pts[i]);
        sum += p.x + p.y;
        if (i == 0)
        {
            s.x0 = s.x1 = p.x;
            s.y0 = s.y1 = p.y;
        }
        else
        {
            s.x0 = p.x < s.x0 ? p.x : s.x0;
            s.y0 = p.y < s.y0 ? p.y : s.y0;
            s.x1 = p.x > s.x1 ? p.x : s.x1;
            s.y1 = p.y > s.y1 ? p.y : s.y1;
        }
        points_.push_back(p);
    }
    if (!numbers(sum))
    {
        points_.resize(s.first);
        return;
    }
    open_run(ItemKind::Shapes);
    shapes_.push_back(s);
    DIL_ITEM_DONE();
}

// Several rings as one outline: each after the first is reached from the first
// ring's first point and left for it again, along one line there and back.
// What an edge leaves to its right the same edge the other way takes away, so
// the seams count for nothing, under either fill rule.
void DrawList::add_path_fill(const Vec2* pts, const int* sizes, int rings, uint32_t col, bool even_odd)
{
    if (rings <= 0 || invisible(col))
        return;
    std::vector<Vec2>& out = grad_scratch_;
    out.clear();
    const Vec2* p     = pts;
    bool        first = true;
    Vec2        home;
    for (int r = 0; r < rings; ++r)
    {
        const int n = sizes[r];
        if (n >= 3)
        {
            out.insert(out.end(), p, p + n);
            out.push_back(p[0]);
            if (first)
            {
                home  = p[0];
                first = false;
            }
            else
                out.push_back(home);
        }
        p += n > 0 ? n : 0;
    }
    add_poly_shape(out.data(), (int)out.size(), item_col(col, alpha_, alpha_flat_), -1, even_odd);
}

void DrawList::add_convex_poly_filled(const Vec2* pts, int n, uint32_t col)
{
    if (n < 3 || invisible(col))
        return;
    add_poly_shape(pts, n, item_col(col, alpha_, alpha_flat_), -1);
}

void DrawList::add_convex_poly_gradient(const Vec2* pts, int n, const Gradient& g, Vec2 from, Vec2 to)
{
    if (n < 3 || !g.any())
        return;
    const int brush = add_brush(g, from, to);
    if (brush >= 0)
        add_poly_shape(pts, n, 0u, brush);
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

    // The axis, as dil_draw.cpp's: through the gradient box's centre, long
    // enough that the whole box projects into 0..1.
    const float rad = g.angle * (kPi / 180.0f);
    const Vec2  dir(sinf(rad), cosf(rad));
    const Vec2  mid((ga.x + gb.x) * 0.5f, (ga.y + gb.y) * 0.5f);
    const float half = fabsf(dir.x) * (gb.x - ga.x) * 0.5f + fabsf(dir.y) * (gb.y - ga.y) * 0.5f;
    const Vec2  from(mid.x - dir.x * half, mid.y - dir.y * half);
    const Vec2  to(mid.x + dir.x * half, mid.y + dir.y * half);

    const int brush = add_brush(g, from, to);
    if (brush < 0)
        return;

    ItemShape s;
    if (device_box(a, b, s.x0, s.y0, s.x1, s.y1) && numbers(s.x0 + s.y0 + s.x1 + s.y1))
    {
        const Corners f = fit_corners(b.x - a.x, b.y - a.y, r);
        const float   k = xf_flat_ ? 1.0f : xf_.a;
        s.kind  = ItemShape::RoundRect;
        s.brush = (int16_t)brush;
        s.r[0] = f.tl * k; s.r[1] = f.tr * k; s.r[2] = f.br * k; s.r[3] = f.bl * k;
        open_run(ItemKind::Shapes);
        shapes_.push_back(s);
        DIL_ITEM_DONE();
        return;
    }

    path_rect(a, b, r);
    std::vector<Vec2>& poly = grad_poly_;
    poly.swap(path_);
    path_.clear();
    add_poly_shape(poly.data(), (int)poly.size(), 0u, brush);
}

// A stroke as the outline of what it covers: one rail along each side of the
// line, joined at the ends (open) or as two rings with a seam between them
// that the fill crosses once each way (closed). The renderer fills where the
// outline winds, so where a line crosses itself is covered once.
void DrawList::add_polyline(const Vec2* pts, int n, uint32_t col, bool closed, float thickness)
{
    if (n < 2 || invisible(col))
        return;

    // Thinner than a pixel is drawn a pixel wide and faded, as a GPU build's.
    const float aa = aa_size();
    if (thickness < aa)
    {
        const float    f = thickness <= 0.0f ? 0.0f : thickness / aa;
        const uint32_t a = (uint32_t)(((col >> 24) & 0xFFu) * f + 0.5f);
        col       = (col & 0x00FFFFFFu) | (a << 24);
        thickness = aa;
        if (invisible(col))
            return;
    }

    const int count = closed ? n : n - 1;   // segments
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

    const float        half = thickness * 0.5f;
    std::vector<Vec2>& left  = grad_inner_;
    std::vector<Vec2>& right = grad_outer_;
    left.resize((size_t)n);
    right.resize((size_t)n);
    for (int i = 0; i < n; ++i)
    {
        const int i_prev = closed ? (i == 0 ? n - 1 : i - 1) : (i == 0 ? 0 : i - 1);
        float dx = (normals_[(size_t)i_prev].x + normals_[(size_t)i].x) * 0.5f;
        float dy = (normals_[(size_t)i_prev].y + normals_[(size_t)i].y) * 0.5f;
        fix_normal2(dx, dy);
        left[(size_t)i]  = Vec2(pts[i].x + dx * half, pts[i].y + dy * half);
        right[(size_t)i] = Vec2(pts[i].x - dx * half, pts[i].y - dy * half);
    }

    std::vector<Vec2>& out = grad_band_;
    out.clear();
    out.reserve((size_t)n * 2 + 3);
    for (int i = 0; i < n; ++i)
        out.push_back(left[(size_t)i]);
    if (closed)
    {
        out.push_back(left[0]);
        out.push_back(right[0]);
        for (int i = n - 1; i >= 1; --i)
            out.push_back(right[(size_t)i]);
        out.push_back(right[0]);
    }
    else
    {
        for (int i = n - 1; i >= 0; --i)
            out.push_back(right[(size_t)i]);
    }
    add_poly_shape(out.data(), (int)out.size(), item_col(col, alpha_, alpha_flat_), -1);
}

//-----------------------------------------------------------------------------
// Recordings
//-----------------------------------------------------------------------------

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
    m.rects   = rects_.size();
    m.quads   = quads_.size();
    m.shapes  = shapes_.size();
    m.points  = points_.size();
    m.brushes = brushes_.size();
    m.stops   = stops_.size();
    m.uvmaps  = uvmaps_.size();
    m.last    = cmds_.back();
    m.sealed  = sealed_;
    clip_stack_.push_back(ClipRect{ -kOpen, -kOpen, kOpen, kOpen });
    return m;
}

namespace {

// Where the runs of `k` began when the recording did.
inline size_t mark_of(const RecordMark& m, ItemKind k)
{
    switch (k)
    {
    case ItemKind::Rects:  return m.rects;
    case ItemKind::Quads:  return m.quads;
    case ItemKind::Shapes: return m.shapes;
    case ItemKind::Mesh:   break;
    }
    return m.idx;
}

} // namespace

bool DrawList::record_end(const RecordMark& m, Vec2 origin, DrawRecording& out)
{
    pop_clip();
    close_cmd();

    bool ok = passes_.size() == m.passes && shaders_.size() == m.shaders && customs_.size() == m.customs;

    auto clear_out = [&out]() {
        out.vtx.clear();
        out.idx.clear();
        out.runs.clear();
        out.vps.clear();
        out.rects.clear();
        out.quads.clear();
        out.shapes.clear();
        out.points.clear();
        out.brushes.clear();
        out.stops.clear();
    };
    clear_out();

    if (ok)
    {
        const float ox = origin.x, oy = origin.y;
        for (size_t k = m.cmds - 1; k < cmds_.size() && ok; ++k)
        {
            const DrawCmd& d    = cmds_[k];
            const size_t   mk   = mark_of(m, d.kind);
            const size_t   from = d.idx_offset > mk ? d.idx_offset : mk;
            const size_t   to   = (size_t)d.idx_offset + d.elem_count;
            if (to <= from)
                continue;
            const bool kept_variant = d.variant != Variant::None && variant_replays(d.variant) &&
                                      d.vparams >= 0 && (size_t)d.vparams < vparams_.size() &&
                                      out.vps.size() < 32767;
            if (d.tex_pass >= 0 || d.effect.any() || d.pass != m.last.pass || d.uvmap != -1 ||
                (d.variant != Variant::None && !kept_variant))
            {
                ok = false;
                break;
            }
            DrawRecording::Run r;
            r.own_clip = !open_clip(d.clip);
            r.clip     = r.own_clip ? ClipRect{ d.clip.x0 - ox, d.clip.y0 - oy, d.clip.x1 - ox, d.clip.y1 - oy }
                                    : ClipRect{};
            r.tex     = d.tex;
            r.sampler = d.sampler;
            r.blend   = d.blend;
            r.kind    = d.kind;
            if (kept_variant)
            {
                r.variant = d.variant;
                r.vp      = (int16_t)out.vps.size();
                out.vps.push_back(vparams_[(size_t)d.vparams]);
            }
            r.count = (uint32_t)(to - from);
            out.runs.push_back(r);

            switch (d.kind)
            {
            case ItemKind::Mesh:
            {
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
                break;
            }
            case ItemKind::Rects:
                for (size_t i = from; i < to; ++i)
                {
                    const ItemRect& s = rects_[i];
                    out.rects.push_back(ItemRect{ s.x0 - ox, s.y0 - oy, s.x1 - ox, s.y1 - oy, s.col });
                }
                break;
            case ItemKind::Quads:
                for (size_t i = from; i < to; ++i)
                {
                    ItemQuad q = quads_[i];
                    q.x0 -= ox; q.y0 -= oy; q.x1 -= ox; q.y1 -= oy;
                    out.quads.push_back(q);
                }
                break;
            case ItemKind::Shapes:
                for (size_t i = from; i < to; ++i)
                {
                    ItemShape s = shapes_[i];
                    s.x0 -= ox; s.y0 -= oy; s.x1 -= ox; s.y1 -= oy;
                    if (s.kind == ItemShape::Poly)
                    {
                        const size_t p0 = s.first;
                        s.first = (uint32_t)out.points.size();
                        for (size_t j = 0; j < s.count; ++j)
                            out.points.push_back(Vec2(points_[p0 + j].x - ox, points_[p0 + j].y - oy));
                    }
                    if (s.brush >= 0)
                    {
                        // Where a pixel is along the axis, from the corner.
                        ItemBrush br = brushes_[(size_t)s.brush];
                        br.t0 += br.tx * ox + br.ty * oy;
                        const size_t s0 = br.first;
                        br.first = (uint32_t)out.stops.size();
                        out.stops.insert(out.stops.end(), stops_.begin() + (std::ptrdiff_t)s0,
                                         stops_.begin() + (std::ptrdiff_t)(s0 + br.count));
                        if (out.brushes.size() >= 32767)
                        {
                            ok = false;
                            break;
                        }
                        s.brush = (int16_t)out.brushes.size();
                        out.brushes.push_back(br);
                    }
                    out.shapes.push_back(s);
                }
                break;
            }
        }
    }
    if (ok)
    {
        const MoveBy unmove{ Vec2(-origin.x, -origin.y) };
        out.vtx.assign(mapped(vtx_.data() + m.vtx, unmove), mapped(vtx_.data() + vtx_.size(), unmove));
    }
    else
        clear_out();

    // As it was before the recording began.
    vtx_.resize(m.vtx);
    idx_.resize(m.idx);
    rects_.resize(m.rects);
    quads_.resize(m.quads);
    shapes_.resize(m.shapes);
    points_.resize(m.points);
    brushes_.resize(m.brushes);
    stops_.resize(m.stops);
    uvmaps_.resize(m.uvmaps);
    cmds_.resize(m.cmds);
    cmds_.back() = m.last;
    passes_.resize(m.passes);
    shaders_.resize(m.shaders);
    vparams_.resize(m.vparams);
    customs_.resize(m.customs);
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
        if (cmds_[k].pass != m.last.pass)
            continue;
        const size_t mk = mark_of(m, cmds_[k].kind);
        if (k + 1 == m.cmds && cmds_[k].idx_offset < mk)
        {
            // The command open before the recording: what it held then keeps
            // its clip, and what the recording joined to it is cut off into a
            // command of its own, to be clipped as below (see dil_draw.cpp's).
            const uint32_t end = cmds_[k].idx_offset + cmds_[k].elem_count;
            if (end <= mk)
                continue;
            const ClipRect& was = cmds_[k].clip;
            if (fmaxf(was.x0, around.x0) == was.x0 && fmaxf(was.y0, around.y0) == was.y0 &&
                fminf(was.x1, around.x1) == was.x1 && fminf(was.y1, around.y1) == was.y1)
                continue;
            DrawCmd tail    = cmds_[k];
            tail.idx_offset = (uint32_t)mk;
            tail.elem_count = end - (uint32_t)mk;
            cmds_[k].elem_count = (uint32_t)mk - cmds_[k].idx_offset;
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

    const float    ox = origin.x, oy = origin.y;
    const ClipRect around = clip();
    size_t at_idx = 0, at_rect = 0, at_quad = 0, at_shape = 0;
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
            c.x0 = fmaxf(c.x0, run.clip.x0 + ox);
            c.y0 = fmaxf(c.y0, run.clip.y0 + oy);
            c.x1 = fminf(c.x1, run.clip.x1 + ox);
            c.y1 = fminf(c.y1, run.clip.y1 + oy);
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
            open_run(run.kind);
            switch (run.kind)
            {
            case ItemKind::Mesh:
                append_offset(idx_, r.idx.data() + at_idx, run.count, base);
                break;
            case ItemKind::Rects:
                for (size_t i = 0; i < run.count; ++i)
                {
                    const ItemRect& s = r.rects[at_rect + i];
                    rects_.push_back(ItemRect{ s.x0 + ox, s.y0 + oy, s.x1 + ox, s.y1 + oy, s.col });
                }
                break;
            case ItemKind::Quads:
                for (size_t i = 0; i < run.count; ++i)
                {
                    ItemQuad q = r.quads[at_quad + i];
                    q.x0 += ox; q.y0 += oy; q.x1 += ox; q.y1 += oy;
                    quads_.push_back(q);
                }
                break;
            case ItemKind::Shapes:
                for (size_t i = 0; i < run.count; ++i)
                {
                    ItemShape s = r.shapes[at_shape + i];
                    s.x0 += ox; s.y0 += oy; s.x1 += ox; s.y1 += oy;
                    if (s.brush >= 0)
                    {
                        if (brushes_.size() >= 32767)
                            continue;
                        ItemBrush br = r.brushes[(size_t)s.brush];
                        br.t0 -= br.tx * ox + br.ty * oy;
                        const size_t s0 = br.first;
                        br.first = (uint32_t)stops_.size();
                        stops_.insert(stops_.end(), r.stops.begin() + (std::ptrdiff_t)s0,
                                      r.stops.begin() + (std::ptrdiff_t)(s0 + br.count));
                        s.brush = (int16_t)brushes_.size();
                        brushes_.push_back(br);
                    }
                    if (s.kind == ItemShape::Poly)
                    {
                        const size_t p0 = s.first;
                        s.first = (uint32_t)points_.size();
                        for (size_t j = 0; j < s.count; ++j)
                            points_.push_back(Vec2(r.points[p0 + j].x + ox, r.points[p0 + j].y + oy));
                    }
                    shapes_.push_back(s);
                }
                break;
            }
            DrawCmd& b = cmds_.back();
            b.elem_count = (uint32_t)(run_size(b.kind) - b.idx_offset);
            cur_variant_ = was_variant;
            cur_vparams_ = was_vparams;
            cur_sampler_ = was;
            cur_blend_   = was_blend;
            tex_stack_.pop_back();
            clip_stack_.pop_back();
        }
        switch (run.kind)
        {
        case ItemKind::Mesh:   at_idx += run.count; break;
        case ItemKind::Rects:  at_rect += run.count; break;
        case ItemKind::Quads:  at_quad += run.count; break;
        case ItemKind::Shapes: at_shape += run.count; break;
        }
    }
}

// Fast frames move a recording in the list by rewriting its vertices, and an
// item is not vertices: this build takes every frame as a full one
// (dil.cpp's set_fast_frames()), so a recording drawn "fixed" is only drawn,
// and there is nothing to move afterwards.
DrawList::ReplaySpan DrawList::replay_fixed(const DrawRecording& r, Vec2 origin)
{
    ReplaySpan s;
    s.around = clip();
    s.v0     = vtx_.size();
    s.c0     = cmds_.size();
    replay(r, origin);
    return s;
}

void DrawList::move_replayed(const DrawRecording&, const ReplaySpan&, Vec2) {}

//-----------------------------------------------------------------------------
// Keys
//-----------------------------------------------------------------------------

namespace {

void item_key(const DrawList& dl, ItemKind kind, uint32_t i, KeyHash& h, float ox, float oy, ClipRect& box)
{
    switch (kind)
    {
    case ItemKind::Rects:
    {
        const ItemRect& r = dl.item_rects()[i];
        h.u((uint64_t)(uint32_t)KeyHash::q32(r.x0 - ox) | ((uint64_t)(uint32_t)KeyHash::q32(r.y0 - oy) << 32));
        h.u(((uint64_t)(uint32_t)KeyHash::q32(r.x1 - ox) | ((uint64_t)(uint32_t)KeyHash::q32(r.y1 - oy) << 32)) ^
            ((uint64_t)r.col * 0xC2B2AE3D27D4EB4Full));
        box = ClipRect{ r.x0, r.y0, r.x1, r.y1 };
        break;
    }
    case ItemKind::Quads:
    {
        const ItemQuad& q = dl.item_quads()[i];
        uint64_t        uv0, uv1;
        memcpy(&uv0, &q.u0, 8);
        memcpy(&uv1, &q.u1, 8);
        h.u(((uint64_t)(uint32_t)KeyHash::q32(q.x0 - ox) | ((uint64_t)(uint32_t)KeyHash::q32(q.y0 - oy) << 32)) ^
            (uv0 * 0x9E3779B97F4A7C15ull));
        h.u(((uint64_t)(uint32_t)KeyHash::q32(q.x1 - ox) | ((uint64_t)(uint32_t)KeyHash::q32(q.y1 - oy) << 32)) ^
            ((uv1 ^ ((uint64_t)q.col << 21)) * 0xC2B2AE3D27D4EB4Full));
        box = ClipRect{ q.x0, q.y0, q.x1, q.y1 };
        break;
    }
    case ItemKind::Shapes:
    {
        const ItemShape& s = dl.item_shapes()[i];
        h.u((uint64_t)s.kind | ((uint64_t)s.col << 8) | ((uint64_t)(s.brush >= 0 ? 1u : 0u) << 40) |
            ((uint64_t)s.even_odd << 41));
        h.q(s.x0 - ox); h.q(s.y0 - oy); h.q(s.x1 - ox); h.q(s.y1 - oy);
        if (s.kind == ItemShape::RoundRect)
        {
            h.bytes(s.r, sizeof s.r);
            h.f(s.border);
            h.u(s.border_col);
        }
        else
        {
            h.u(s.count);
            const std::vector<Vec2>& pts = dl.item_points();
            for (uint32_t j = 0; j < s.count && (size_t)s.first + j < pts.size(); ++j)
            {
                const Vec2 p = pts[(size_t)s.first + j];
                h.u((uint64_t)(uint32_t)KeyHash::q32(p.x - ox) | ((uint64_t)(uint32_t)KeyHash::q32(p.y - oy) << 32));
            }
        }
        if (s.brush >= 0 && (size_t)s.brush < dl.item_brushes().size())
        {
            const ItemBrush& br = dl.item_brushes()[(size_t)s.brush];
            h.f(br.tx);
            h.f(br.ty);
            h.f(br.t0 + br.tx * ox + br.ty * oy);
            for (uint32_t j = 0; j < br.count && (size_t)br.first + j < dl.item_stops().size(); ++j)
            {
                const GradientStop& st = dl.item_stops()[(size_t)br.first + j];
                h.f(st.at);
                h.u(st.col);
            }
        }
        // A pixel each way: the edge's coverage reaches the pixels it crosses.
        box = ClipRect{ s.x0 - 1.0f, s.y0 - 1.0f, s.x1 + 1.0f, s.y1 + 1.0f };
        break;
    }
    case ItemKind::Mesh:
        box = ClipRect{};
        break;
    }
}

} // namespace

#undef DIL_ITEM_DONE

} // namespace dil
