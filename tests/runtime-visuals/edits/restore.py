import io

MIDDLE = r'''    const Vec2     uv   = draw_shared().white_uv;
    const uint32_t colt = col_clear(col);
    const DrawIdx  base = dl.vtx_index();
    const int      segs = closed ? n : n - 1;

    dl.prim_reserve((size_t)segs * 18, (size_t)n * 4);
    for (const Station& s : st)
    {
        dl.prim_vtx(s.lo, uv, colt);
        dl.prim_vtx(s.li, uv, col);
        dl.prim_vtx(s.ri, uv, col);
        dl.prim_vtx(s.ro, uv, colt);
    }

    for (int i = 0; i < segs; ++i)
    {
        const DrawIdx a = base + (DrawIdx)(i * 4);
        const DrawIdx b = base + (DrawIdx)((((i + 1) == n) ? 0 : (i + 1)) * 4);

        // left fringe, core, right fringe
        dl.prim_idx(a + 0); dl.prim_idx(b + 0); dl.prim_idx(b + 1);
        dl.prim_idx(b + 1); dl.prim_idx(a + 1); dl.prim_idx(a + 0);
        dl.prim_idx(a + 1); dl.prim_idx(b + 1); dl.prim_idx(b + 2);
        dl.prim_idx(b + 2); dl.prim_idx(a + 2); dl.prim_idx(a + 1);
        dl.prim_idx(a + 2); dl.prim_idx(b + 2); dl.prim_idx(b + 3);
        dl.prim_idx(b + 3); dl.prim_idx(a + 3); dl.prim_idx(a + 2);
    }
}

// A fringe across the flat end of an open stroke, so a cap is as soft as the
// sides are. `away` points out of the stroke.
void emit_end_fringe(DrawList& dl, const Station& s, Vec2 away, float aa, uint32_t col)
{
    const Vec2     uv   = draw_shared().white_uv;
    const uint32_t colt = col_clear(col);
    const Vec2     d(away.x * aa, away.y * aa);

    const DrawIdx base = dl.vtx_index();
    dl.prim_reserve(18, 6);
    dl.prim_vtx(s.lo, uv, colt);
    dl.prim_vtx(s.li, uv, col);
    dl.prim_vtx(s.ri, uv, col);
    dl.prim_vtx(s.ro, uv, colt);
    dl.prim_vtx(Vec2(s.li.x + d.x, s.li.y + d.y), uv, colt);
    dl.prim_vtx(Vec2(s.ri.x + d.x, s.ri.y + d.y), uv, colt);

    // The two opaque rails fade straight out, and the corners close the gap to
    // the clear rails beside them.
    dl.prim_idx(base + 1); dl.prim_idx(base + 2); dl.prim_idx(base + 5);
    dl.prim_idx(base + 5); dl.prim_idx(base + 4); dl.prim_idx(base + 1);
    dl.prim_idx(base + 0); dl.prim_idx(base + 1); dl.prim_idx(base + 4);
    dl.prim_idx(base + 2); dl.prim_idx(base + 3); dl.prim_idx(base + 5);
}

// Half a disc on the end of an open stroke: opaque out to half_in, fading to
// nothing at half_out, and flat where it meets the stroke.
void emit_round_cap(DrawList& dl, Vec2 p, Vec2 n, Vec2 away,
                    float half_in, float half_out, float tol, uint32_t col)
{
    const Vec2     uv   = draw_shared().white_uv;
    const uint32_t colt = col_clear(col);
    const int      n_st = round_steps(half_out, kPi, tol);

    // From the left rail, round through `away`, to the right rail.
    const float a0 = atan2f(n.y, n.x);
    const float turn = cross(n, away) > 0.0f ? kPi : -kPi;

    const DrawIdx base = dl.vtx_index();
    dl.prim_reserve((size_t)n_st * 9, (size_t)(n_st + 1) * 2 + 1);
    dl.prim_vtx(p, uv, col);
    for (int i = 0; i <= n_st; ++i)
    {
        const float t = a0 + turn * ((float)i / (float)n_st);
        const Vec2  d(cosf(t), sinf(t));
        dl.prim_vtx(Vec2(p.x + d.x * half_in,  p.y + d.y * half_in),  uv, col);
        dl.prim_vtx(Vec2(p.x + d.x * half_out, p.y + d.y * half_out), uv, colt);
    }
    for (int i = 0; i < n_st; ++i)
    {
        const DrawIdx a = base + 1 + (DrawIdx)(i * 2);
        const DrawIdx b = a + 2;
        dl.prim_idx(base); dl.prim_idx(a); dl.prim_idx(b);
        dl.prim_idx(a); dl.prim_idx(b); dl.prim_idx(b + 1);
        dl.prim_idx(b + 1); dl.prim_idx(a + 1); dl.prim_idx(a);
    }
}

} // namespace

void stroke_path(DrawList& dl, const Path& p, uint32_t col, const StrokeStyle& style)
{
    if (invisible(col) || style.width <= 0.0f || p.empty())
        return;

    const float aa = dl.fringe_px();

    // Thinner than a pixel cannot be drawn by narrowing the opaque core, so it
    // is drawn a pixel wide and faded instead -- which is what a hairline
    // actually looks like.
    float width = style.width;
    if (width < aa)
    {
        const float f = width / aa;
        const uint32_t a = (uint32_t)(((col >> 24) & 0xFFu) * f + 0.5f);
        col   = (col & 0x00FFFFFFu) | (a << 24);
        width = aa;
        if (invisible(col))
            return;
    }

    const float half_in  = (width - aa) * 0.5f;
    const float half_out = half_in + aa;
    const float tol      = p.tolerance();

    std::vector<Vec2>    line;
    std::vector<Station> st;

    dl.prim_begin();
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const Vec2* src = p.contour(ci);
        int         n   = p.contour_size(ci);
        bool        closed = p.contour_closed(ci);
        if (n < 2)
        {
            // A contour of one point is a dot, and only a round cap shows it:
            // two half-discs back to back.
            if (n == 1 && style.cap == Cap::Round)
            {
                emit_round_cap(dl, src[0], Vec2(1.0f, 0.0f), Vec2(0.0f, 1.0f),
                               half_in, half_out, tol, col);
                emit_round_cap(dl, src[0], Vec2(-1.0f, 0.0f), Vec2(0.0f, -1.0f),
                               half_in, half_out, tol, col);
            }
            continue;
        }

        line.assign(src, src + n);
        // A closed contour written with its last point on top of its first has
        // one segment of no length in it, which has no direction.
        if (closed && n > 2 &&
            fabsf(line[0].x - line[(size_t)n - 1].x) < 1e-6f &&
            fabsf(line[0].y - line[(size_t)n - 1].y) < 1e-6f)
        {
            line.pop_back();
            n = (int)line.size();
        }
        if (n < 2)
            continue;
        if (n == 2 && closed)
            closed = false;   // there and back is a line, not a loop

        // A square cap is a flat one on a line that reaches half a width
        // further at each end.
        if (!closed && style.cap == Cap::Square)
        {
            const Vec2 d0 = unit(Vec2(line[0].x - line[1].x, line[0].y - line[1].y));
            const Vec2 d1 = unit(Vec2(line[(size_t)n - 1].x - line[(size_t)n - 2].x,
                                      line[(size_t)n - 1].y - line[(size_t)n - 2].y));
            const float reach = width * 0.5f;
            line[0] = Vec2(line[0].x + d0.x * reach, line[0].y + d0.y * reach);
            line[(size_t)n - 1] = Vec2(line[(size_t)n - 1].x + d1.x * reach,
                                       line[(size_t)n - 1].y + d1.y * reach);
        }

        st.clear();
        for (int i = 0; i < n; ++i)
        {
            const bool first = i == 0, last = i == n - 1;
            const Vec2 d_prev = (first && !closed)
                ? Vec2()
                : unit(Vec2(line[(size_t)i].x - line[(size_t)(i ? i - 1 : n - 1)].x,
                            line[(size_t)i].y - line[(size_t)(i ? i - 1 : n - 1)].y));
            const Vec2 d_next = (last && !closed)
                ? Vec2()
                : unit(Vec2(line[(size_t)(i + 1 == n ? 0 : i + 1)].x - line[(size_t)i].x,
                            line[(size_t)(i + 1 == n ? 0 : i + 1)].y - line[(size_t)i].y));

            if (first && !closed)
                st.push_back(plain(line[0], left_of(d_next), half_in, half_out));
            else if (last && !closed)
                st.push_back(plain(line[(size_t)i], left_of(d_prev), half_in, half_out));
            else
                corner_stations(st, line[(size_t)i], left_of(d_prev), left_of(d_next),
                                half_in, half_out, style.join, style.miter_limit, tol);
        }

        emit_strip(dl, st, closed, col);

        if (!closed && !st.empty())
        {
            const Vec2 back  = unit(Vec2(line[0].x - line[1].x, line[0].y - line[1].y));
            const Vec2 ahead = unit(Vec2(line[(size_t)n - 1].x - line[(size_t)n - 2].x,
                                         line[(size_t)n - 1].y - line[(size_t)n - 2].y));
            if (style.cap == Cap::Round)
            {
                emit_round_cap(dl, line[0], left_of(Vec2(-back.x, -back.y)), back,
                               half_in, half_out, tol, col);
                emit_round_cap(dl, line[(size_t)n - 1], left_of(ahead), ahead,
                               half_in, half_out, tol, col);
            }
            else
            {
                emit_end_fringe(dl, st.front(), back, aa, col);
                emit_end_fringe(dl, st.back(), ahead, aa, col);
            }
        }
    }
    dl.prim_end();
}

//-----------------------------------------------------------------------------
// The tessellator
//-----------------------------------------------------------------------------

namespace {

// A contour ready to be cut up: its points, which way round it is wound, and
// the box it sits in.
struct Ring
{
    std::vector<Vec2> pts;
    float             area = 0.0f;
    Vec2              lo, hi;
    bool              hole = false;
    int               into = -1;   // the ring this one is a hole in
};

bool inside(const std::vector<Vec2>& poly, Vec2 q)
{
    bool in = false;
    const int n = (int)poly.size();
    for (int i = n - 1, j = 0; j < n; i = j++)
    {
        const Vec2& a = poly[(size_t)i];
        const Vec2& b = poly[(size_t)j];
        if ((b.y > q.y) != (a.y > q.y))
        {
            const float t = (q.y - b.y) / (a.y - b.y);
            if (q.x < b.x + t * (a.x - b.x))
                in = !in;
        }
    }
    return in;
}

// How many contours a point is inside, and the sum of their windings: the two
// numbers the two fill rules are defined on.
void containment(const std::vector<Ring>& rings, int self, Vec2 q, int& count, int& winding)
{
    count = winding = 0;
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        if (i == self)
            continue;
        if (q.x < rings[(size_t)i].lo.x || q.x > rings[(size_t)i].hi.x ||
            q.y < rings[(size_t)i].lo.y || q.y > rings[(size_t)i].hi.y)
            continue;
        if (!inside(rings[(size_t)i].pts, q))
            continue;
        ++count;
        winding += rings[(size_t)i].area > 0.0f ? 1 : -1;
    }
}

inline float tri_area2(Vec2 a, Vec2 b, Vec2 c)
{
    return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
}

bool point_in_tri(Vec2 p, Vec2 a, Vec2 b, Vec2 c)
{
    const float d0 = tri_area2(a, b, p);
    const float d1 = tri_area2(b, c, p);
    const float d2 = tri_area2(c, a, p);
    const bool neg = d0 < 0.0f || d1 < 0.0f || d2 < 0.0f;
    const bool pos = d0 > 0.0f || d1 > 0.0f || d2 > 0.0f;
    return !(neg && pos);
}

// Ear clipping. The polygon is expected wound the way `area2` reports positive,
// which is what `tri_area2 > 0` then means by "convex here".
void ear_clip(const std::vector<Vec2>& poly, std::vector<int>& tris)
{
    const int n = (int)poly.size();
    if (n < 3)
        return;

    std::vector<int> v((size_t)n);
    for (int i = 0; i < n; ++i)
        v[(size_t)i] = i;

    int remaining = n;
    int guard     = n * n + 16;   // a polygon that cannot be cut must still stop
    while (remaining > 3 && guard-- > 0)
    {
        bool cut = false;
        for (int i = 0; i < remaining; ++i)
        {
            const int ia = v[(size_t)((i + remaining - 1) % remaining)];
            const int ib = v[(size_t)i];
            const int ic = v[(size_t)((i + 1) % remaining)];
            const Vec2 a = poly[(size_t)ia], b = poly[(size_t)ib], c = poly[(size_t)ic];

            if (tri_area2(a, b, c) <= 0.0f)
                continue;   // reflex, or flat

            bool clear = true;
            for (int k = 0; k < remaining && clear; ++k)
            {
                const int ik = v[(size_t)k];
                if (ik == ia || ik == ib || ik == ic)
                    continue;
                if (point_in_tri(poly[(size_t)ik], a, b, c))
                    clear = false;
            }
            if (!clear)
                continue;

            tris.push_back(ia);
            tris.push_back(ib);
            tris.push_back(ic);
            v.erase(v.begin() + i);
            --remaining;
            cut = true;
            break;
        }
        if (!cut)
        {
            // Self-intersecting, or degenerate. Rather than loop for ever, fan
            // what is left: wrong in those corner cases, and drawn.
            break;
        }
    }
    for (int i = 1; i + 1 < remaining; ++i)
    {
        tris.push_back(v[0]);
        tris.push_back(v[(size_t)i]);
        tris.push_back(v[(size_t)i + 1]);
    }
}

// Cuts a hole into the ring around it: the hole's rightmost point is joined to
// a point on the outer ring that it can see, and the two become one contour
// traced through the bridge and back. The textbook construction.
void bridge_hole(std::vector<Vec2>& outer, const std::vector<Vec2>& hole)
{
    if (hole.size() < 3 || outer.size() < 3)
        return;

    size_t hi = 0;
    for (size_t i = 1; i < hole.size(); ++i)
        if (hole[i].x > hole[hi].x)
            hi = i;
    const Vec2 h = hole[hi];

    // The nearest outer vertex that the bridge can reach without crossing the
    // outer ring. Tried in order of distance, which is cheap and finds one
    // immediately in every ordinary case.
    std::vector<std::pair<float, size_t>> order;
    order.reserve(outer.size());
    for (size_t i = 0; i < outer.size(); ++i)
    {
        const float dx = outer[i].x - h.x, dy = outer[i].y - h.y;
        order.push_back({ dx * dx + dy * dy, i });
    }
    std::sort(order.begin(), order.end());

    size_t pick = order.empty() ? 0 : order[0].second;
    for (const auto& cand : order)
    {
        const Vec2 o = outer[cand.second];
        bool blocked = false;
        for (size_t i = 0, j = outer.size() - 1; i < outer.size() && !blocked; j = i++)
        {
            if (i == cand.second || j == cand.second)
                continue;
            const Vec2 a = outer[j], b = outer[i];
            const float d1 = tri_area2(h, o, a), d2 = tri_area2(h, o, b);
            const float d3 = tri_area2(a, b, h), d4 = tri_area2(a, b, o);
            if (((d1 > 0.0f) != (d2 > 0.0f)) && ((d3 > 0.0f) != (d4 > 0.0f)))
                blocked = true;
        }
        if (!blocked)
        {
            pick = cand.second;
            break;
        }
    }

    std::vector<Vec2> merged;
    merged.reserve(outer.size() + hole.size() + 2);
    for (size_t i = 0; i <= pick; ++i)
        merged.push_back(outer[i]);
    for (size_t k = 0; k < hole.size(); ++k)
        merged.push_back(hole[(hi + k) % hole.size()]);
    merged.push_back(h);
    for (size_t i = pick; i < outer.size(); ++i)
        merged.push_back(outer[i]);
    outer.swap(merged);
}

} // namespace

void fill_path(DrawList& dl, const Path& p, uint32_t col, FillRule rule)
{
    if (invisible(col) || p.empty())
        return;

    // ---- the contours ------------------------------------------------------
    std::vector<Ring> rings;
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const int n = p.contour_size(ci);
        if (n < 3)
            continue;
        Ring r;
        r.pts.assign(p.contour(ci), p.contour(ci) + n);
        // A contour written with its last point on top of its first has a
        // segment of no length in it, which the tessellator would trip on.
        if (r.pts.size() > 3 &&
            fabsf(r.pts.front().x - r.pts.back().x) < 1e-6f &&
            fabsf(r.pts.front().y - r.pts.back().y) < 1e-6f)
            r.pts.pop_back();
        if (r.pts.size() < 3)
            continue;
        r.area = area2(r.pts.data(), (int)r.pts.size());
        if (fabsf(r.area) < 1e-6f)
            continue;
        r.lo = r.hi = r.pts[0];
        for (const Vec2& q : r.pts)
        {
            r.lo.x = q.x < r.lo.x ? q.x : r.lo.x;
            r.lo.y = q.y < r.lo.y ? q.y : r.lo.y;
            r.hi.x = q.x > r.hi.x ? q.x : r.hi.x;
            r.hi.y = q.y > r.hi.y ? q.y : r.hi.y;
        }
        rings.push_back(std::move(r));
    }
    if (rings.empty())
        return;

    // ---- which of them are holes -------------------------------------------
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        // A point that is certainly on the ring rather than beside it: the
        // midpoint of an edge is inside every other ring this one is inside.
        const Vec2 a = rings[(size_t)i].pts[0];
        const Vec2 b = rings[(size_t)i].pts[1];
        const Vec2 q((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);

        int count = 0, winding = 0;
        containment(rings, i, q, count, winding);

        if (rule == FillRule::OddEven)
            rings[(size_t)i].hole = (count % 2) != 0;
        else
            rings[(size_t)i].hole = winding != 0 &&
                                    ((rings[(size_t)i].area > 0.0f) != (winding > 0));

        if (rings[(size_t)i].hole)
        {
            // The smallest ring containing it is the one it is a hole in.
            float best = 0.0f;
            for (int j = 0; j < (int)rings.size(); ++j)
            {
                if (j == i || rings[(size_t)j].hole)
                    continue;
                if (!inside(rings[(size_t)j].pts, q))
                    continue;
                const float a2 = fabsf(rings[(size_t)j].area);
                if (rings[(size_t)i].into < 0 || a2 < best)
                {
                    rings[(size_t)i].into = j;
                    best = a2;
                }
            }
        }
    }
    // A hole with nothing around it is not a hole after all -- a path whose one
    // contour is wound the "wrong" way is still a shape.
    for (Ring& r : rings)
        if (r.hole && r.into < 0)
            r.hole = false;

'''

p = 'dil/render/dil_path.cpp'
s = io.open(p, encoding='utf-8', newline='').read()

HEAD = '''void emit_strip(DrawList& dl, const std::vector<Station>& st, bool closed, uint32_t col)
{
    const int n = (int)st.size();
    if (n < 2)
        return;

'''
i = s.index(HEAD) + len(HEAD)
io.open(p, 'w', encoding='utf-8', newline='').write(s[:i] + MIDDLE + s[i:])
print('ok')
