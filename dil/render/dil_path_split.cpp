// DIL - fills whose contours cross. See split_crossings() in
// dil_path.h.
//
// fill_path() cuts each contour into triangles by ear clipping, and works the
// fill rule out between whole contours: right for every path whose contours
// never cross, which is nearly every path, and wrong for a pentagram, a figure
// of eight, or two overlapping circles under the winding rule. This turns such
// a path into one that does not cross and fills the same pixels:
//
//   1. every segment is cut where another one crosses or touches it, and the
//      points that land on top of one another become one vertex;
//   2. each piece is kept only if the rule fills one side of it and not the
//      other -- the winding number is counted just left and just right of its
//      middle -- and turned so that the filled side is on its left;
//   3. the kept pieces are walked into closed contours.
//
// What comes out is the boundary of the filled region, with nothing crossing,
// and an even-odd fill of it is the original fill. Brute force -- every segment
// against every other, pruned by a sort on x -- and done once per path rather
// than once per frame: a ShapePath keeps the result until its path changes.
//
// Linked by every screen with a Shape (the user's choice, G0), a Canvas that
// fills, or a vector icon (dil_vicon.cpp), and by nothing else.
#include "dil/render/dil_path.h"

#include <math.h>

#include <algorithm>
#include <vector>

namespace dil {

namespace {

inline float cross2(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }

struct Seg
{
    int   a, b;          // vertex indices
    float lo_x, hi_x;    // for the sweep
    int   first = 0;     // the first band of y it is in
};

struct Cut
{
    float t;
    int   v;
};

// How many times the pieces of a split path wind round the two sides of one
// of them, counted exactly: a ray from the piece's middle, along x for a piece
// that runs more up than across and along y for the others, and every other
// piece it passes counted -- the piece itself, and any piece between the same
// two vertices, only for the side the ray leaves towards.
//
// It was the path's winding at two points two thousandths of a pixel either
// side of the middle. A corner of one contour within a few hundredths of a
// pixel of another's edge makes pieces shorter and wedges thinner than that:
// a point meant for one side of a piece was past the next piece too, the
// piece was kept or dropped wrongly, and the contours walked from what was
// left had nothing to do with the shape -- two thin triangles filled a
// hundred pixels wrong (review 2026-11-11, the path fuzzer). Nothing here
// steps aside by any distance, and the pieces are what is counted, so where
// the vertices were put is where the edges are.
//
// The pieces filed into bands of y and of x, so a ray is tried against only
// those that cross its band: asking every piece was the splitter's square
// cost (a long PathText outline with one crossing).
class PieceWinding
{
public:
    struct Piece
    {
        int a, b;   // vertices, a != b
    };

    PieceWinding(const std::vector<Vec2>& verts, const std::vector<Piece>& pieces) : verts_(verts), pieces_(pieces)
    {
        if (pieces_.empty())
            return;
        double lo[2] = { 1e300, 1e300 }, hi[2] = { -1e300, -1e300 };
        for (const Piece& e : pieces_)
            for (const int v : { e.a, e.b })
                for (int ax = 0; ax < 2; ++ax)
                {
                    const double c = coord(v, ax);
                    lo[ax] = c < lo[ax] ? c : lo[ax];
                    hi[ax] = c > hi[ax] ? c : hi[ax];
                }
        for (int ax = 0; ax < 2; ++ax)
        {
            // As many bands as leave the filing at about three places a
            // piece: where the pieces are short along this axis -- a long
            // chart's along x -- that is nearly a band each, and a ray meets
            // two or three; where they are long, a few bands hold them all
            // and more bands would hold them all again. A band for every
            // square root of the pieces, whatever their lengths, left a
            // hundred pieces to a band for a chart of 16 000 points, each of
            // them asked by each (review 2026-11-13g).
            double reach = 0.0;
            for (const Piece& e : pieces_)
                reach += fabs(coord(e.b, ax) - coord(e.a, ax));
            const double range = hi[ax] - lo[ax], n = (double)pieces_.size();
            double       want  = range > 0.0 && reach > 0.0 ? 3.0 * n * range / reach : 1.0;
            want               = want > n * 0.5 ? n * 0.5 : want;
            const int bands    = want < 1.0 ? 1 : want > 65536.0 ? 65536 : (int)want;
            lo_[ax]   = lo[ax];
            step_[ax] = range / (double)bands;
            if (!(step_[ax] > 0.0))
                step_[ax] = 1.0;
            bands_[ax] = bands;
            // Counted, then filed: one run of piece numbers for all the bands.
            std::vector<uint32_t>& start = start_[ax];
            start.assign((size_t)bands + 1, 0);
            for (const Piece& e : pieces_)
            {
                const double ca = coord(e.a, ax), cb = coord(e.b, ax);
                for (int i = band_of(ca < cb ? ca : cb, ax), i1 = band_of(ca < cb ? cb : ca, ax); i <= i1; ++i)
                    ++start[(size_t)i + 1];
            }
            for (int i = 0; i < bands; ++i)
                start[(size_t)i + 1] += start[(size_t)i];
            band_[ax].resize(start[(size_t)bands]);
            std::vector<uint32_t> fill(start.begin(), start.end() - 1);
            for (size_t k = 0; k < pieces_.size(); ++k)
            {
                const double ca = coord(pieces_[k].a, ax), cb = coord(pieces_[k].b, ax);
                for (int i = band_of(ca < cb ? ca : cb, ax), i1 = band_of(ca < cb ? cb : ca, ax); i <= i1; ++i)
                    band_[ax][fill[(size_t)i]++] = (uint32_t)k;
            }
        }
    }

    // The winding just to the left (y down: the side (d.y, -d.x) points to)
    // and just to the right of piece `k`. Only whether each is 0, or odd, is
    // meant: a ray along y counts the other way round.
    void sides(size_t k, int& left, int& right) const
    {
        const Piece& me = pieces_[k];
        const double dx = coord(me.b, 0) - coord(me.a, 0), dy = coord(me.b, 1) - coord(me.a, 1);
        // The axis the ray runs along, and the one it is level on: across the
        // piece, by its slope -- unless the band that ray is in holds many
        // pieces and the other way's holds few. Taken by the slope alone, the
        // upright pieces of a long chart that keeps to its base line -- every
        // spike of it, and every piece the rounding left exactly upright --
        // each asked all the pieces along that line, and the splitter's cost
        // was the square of the points again (review 2026-11-13g).
        int along = fabs(dy) >= fabs(dx) ? 0 : 1;
        {
            const size_t ray[2] = { held(band_of((coord(me.a, 1) + coord(me.b, 1)) * 0.5, 1), 1),
                                    held(band_of((coord(me.a, 0) + coord(me.b, 0)) * 0.5, 0), 0) };
            if (ray[along] > 32 && ray[along] > ray[1 - along] * 4)
                along = 1 - along;
        }
        const int    level   = 1 - along;
        const double q_along = (coord(me.a, along) + coord(me.b, along)) * 0.5;
        const double q_level = (coord(me.a, level) + coord(me.b, level)) * 0.5;
        // A ray along the piece itself: a piece counts as met when it starts
        // at or before the ray's level and ends past it, which is the ray a
        // hair to the side `level` grows towards -- beside this piece from
        // end to end, and beside any other on its line. What it counts is the
        // winding on that side; the other side's differs by this piece and
        // the ones between its two vertices (`own`), which the ray misses.
        const bool beside = coord(me.a, level) == coord(me.b, level);
        // The side the ray leaves from, and so passes the piece itself: the
        // left one when the left normal points back along the ray.
        const bool left_passes = along == 0 ? dy < 0.0 : dx > 0.0;

        int                   others = 0, own = 0;
        const int             band   = band_of(q_level, level);
        const uint32_t* const first  = band_[level].data() + start_[level][(size_t)band];
        for (const uint32_t *at = first, *end = first + held(band, level); at != end; ++at)
        {
            const Piece& e = pieces_[*at];
            if (beside && ((e.a == me.a && e.b == me.b) || (e.a == me.b && e.b == me.a)))
            {
                own += e.a == me.a ? 1 : -1;   // the way this piece runs, or back along it
                continue;
            }
            const double al = coord(e.a, level), bl = coord(e.b, level);
            int          up = 0;
            if (al <= q_level && bl > q_level)
                up = 1;
            else if (bl <= q_level && al > q_level)
                up = -1;
            if (!up)
                continue;
            if ((e.a == me.a && e.b == me.b) || (e.a == me.b && e.b == me.a))
            {
                own += up;
                continue;
            }
            // Further along the ray than its start where it is level with it.
            const double aa = coord(e.a, along), ba = coord(e.b, along);
            const double cr = (ba - aa) * (q_level - al) - (bl - al) * (q_along - aa);
            if (up > 0 ? cr > 0.0 : cr < 0.0)
                others += up;
        }
        if (!beside)
        {
            left  = others + (left_passes ? own : 0);
            right = others + (left_passes ? 0 : own);
            return;
        }
        // Left less right, as the rays above count it: +1 for each piece this
        // way along y, -1 along x. The ray is on the side `level` grows
        // towards, which is the left when the left normal (dy, -dx) points there.
        const int  step      = along == 1 ? own : -own;
        const bool ray_left  = along == 1 ? dy > 0.0 : dx < 0.0;
        left  = ray_left ? others : others + step;
        right = ray_left ? others - step : others;
    }

private:
    const std::vector<Vec2>&           verts_;
    const std::vector<Piece>&          pieces_;
    // Per axis: the pieces of every band one after another, and where each band's start.
    std::vector<uint32_t> band_[2], start_[2];
    int                   bands_[2] = { 1, 1 };
    double                lo_[2] = { 0.0, 0.0 }, step_[2] = { 1.0, 1.0 };

    size_t held(int band, int ax) const { return start_[ax][(size_t)band + 1] - start_[ax][(size_t)band]; }

    double coord(int v, int ax) const { return ax == 0 ? (double)verts_[(size_t)v].x : (double)verts_[(size_t)v].y; }

    int band_of(double c, int ax) const
    {
        const double f = (c - lo_[ax]) / step_[ax];
        const int    n = bands_[ax];
        return !(f > 0.0) ? 0 : f >= (double)n ? n - 1 : (int)f;
    }
};

inline bool filled(int w, FillRule rule)
{
    return rule == FillRule::Winding ? w != 0 : (w & 1) != 0;
}

int find_root(std::vector<int>& parent, int v)
{
    while (parent[(size_t)v] != v)
    {
        parent[(size_t)v] = parent[(size_t)parent[(size_t)v]];
        v = parent[(size_t)v];
    }
    return v;
}

} // namespace

bool split_crossings(const Path& in, FillRule rule, Path& out)
{
    // ---- the vertices and segments -----------------------------------------
    // Scratch kept across calls: an animated Shape re-splits every frame, and
    // nearly every path has no crossings at all, so the common case should
    // allocate nothing (controls audit 2026-10-18).
    static thread_local std::vector<Vec2> verts;
    static thread_local std::vector<Seg>  segs;
    verts.clear();
    segs.clear();
    for (int ci = 0; ci < in.contour_count(); ++ci)
    {
        const Vec2* pts = in.contour(ci);
        int         n   = in.contour_size(ci);
        if (n >= 2 && fabsf(pts[0].x - pts[n - 1].x) < kSamePoint && fabsf(pts[0].y - pts[n - 1].y) < kSamePoint)
            --n;   // written closed: the last point is the first
        if (n < 3)
            continue;
        const int base = (int)verts.size();
        for (int i = 0; i < n; ++i)
            verts.push_back(pts[i]);
        for (int i = 0; i < n; ++i)
        {
            Seg s;
            s.a = base + i;
            s.b = base + (i + 1) % n;
            const Vec2 pa = verts[(size_t)s.a], pb = verts[(size_t)s.b];
            s.lo_x = pa.x < pb.x ? pa.x : pb.x;
            s.hi_x = pa.x > pb.x ? pa.x : pb.x;
            segs.push_back(s);
        }
    }
    if (segs.size() < 3)
        return false;

    // ---- where they cross ---------------------------------------------------
    // The per-segment cut lists are only made once a first crossing is found:
    // until then the pass is a read-only sweep.
    static thread_local std::vector<std::vector<Cut>> cuts;
    //
    // Filed into bands of y first (about the square root of how many there
    // are), and swept along x inside each: sorted on x alone, a segment was
    // tried against every one above and below it -- every line of a block of
    // glyph outlines against every other line. A pair in several bands is
    // tried in the first they share. The bands are a ten-thousandth wider
    // than the segments, as the test below is.
    static thread_local std::vector<int> order, band_start, band_fill;
    int   bands = (int)sqrtf((float)segs.size());
    bands       = bands < 1 ? 1 : bands > 256 ? 256 : bands;
    float y_lo = 1e30f, y_hi = -1e30f;
    for (const Seg& sg : segs)
    {
        const float ya = verts[(size_t)sg.a].y, yb = verts[(size_t)sg.b].y;
        y_lo = fminf(y_lo, fminf(ya, yb));
        y_hi = fmaxf(y_hi, fmaxf(ya, yb));
    }
    const float band_h = (y_hi - y_lo) / (float)bands;
    if (!(band_h > 0.0f))
        bands = 1;
    const auto band_of = [&](float y) {
        if (bands == 1)
            return 0;
        const int k = (int)((y - y_lo) / band_h);
        return k < 0 ? 0 : k >= bands ? bands - 1 : k;
    };
    const auto last_band = [&](const Seg& sg) {
        const float ya = verts[(size_t)sg.a].y, yb = verts[(size_t)sg.b].y;
        return band_of((ya > yb ? ya : yb) + 1e-4f);
    };
    band_start.assign((size_t)bands + 1, 0);
    for (Seg& sg : segs)
    {
        const float ya = verts[(size_t)sg.a].y, yb = verts[(size_t)sg.b].y;
        sg.first = band_of((ya < yb ? ya : yb) - 1e-4f);
        for (int k = sg.first, k1 = last_band(sg); k <= k1; ++k)
            ++band_start[(size_t)k + 1];
    }
    for (int k = 0; k < bands; ++k)
        band_start[(size_t)k + 1] += band_start[(size_t)k];
    order.resize((size_t)band_start[(size_t)bands]);
    band_fill.assign(band_start.begin(), band_start.end() - 1);
    for (size_t i = 0; i < segs.size(); ++i)
        for (int k = segs[i].first, k1 = last_band(segs[i]); k <= k1; ++k)
            order[(size_t)band_fill[(size_t)k]++] = (int)i;

    bool crossed = false;
    bool touch   = false;   // two segments that are not neighbours meet at their ends
    const float eps = 1e-5f;
    // How far from a line still counts as on it: a thousandth of a pixel, or
    // a few of the steps the shape's furthest numbers go in (as the merge of
    // vertices below).
    float reach = 0.0f;
    for (const Vec2& v : verts)
        reach = fmaxf(reach, fmaxf(fabsf(v.x), fabsf(v.y)));
    const float line_tol  = fmaxf(1e-3f, reach * 2.4e-7f);
    const float line_tol2 = line_tol * line_tol;
    // The cut lists, emptied for this path at its first cut.
    const auto first_cut = [&]() {
        if (crossed)
            return;
        for (std::vector<Cut>& c : cuts)
            c.clear();
        if (cuts.size() < segs.size())
            cuts.resize(segs.size());
        crossed = true;
    };
    for (int band = 0; band < bands; ++band)
    {
    const size_t band_lo = (size_t)band_start[(size_t)band], band_hi = (size_t)band_start[(size_t)band + 1];
    std::sort(order.begin() + (std::ptrdiff_t)band_lo, order.begin() + (std::ptrdiff_t)band_hi,
              [&](int x, int y) { return segs[(size_t)x].lo_x < segs[(size_t)y].lo_x; });
    for (size_t oi = band_lo; oi < band_hi; ++oi)
    {
        const int   i  = order[oi];
        const Seg&  si = segs[(size_t)i];
        const Vec2  p  = verts[(size_t)si.a];
        const Vec2  r(verts[(size_t)si.b].x - p.x, verts[(size_t)si.b].y - p.y);
        float lo_y = p.y < p.y + r.y ? p.y : p.y + r.y;
        float hi_y = p.y > p.y + r.y ? p.y : p.y + r.y;

        for (size_t oj = oi + 1; oj < band_hi; ++oj)
        {
            const int  j  = order[oj];
            const Seg& sj = segs[(size_t)j];
            if (sj.lo_x > si.hi_x + 1e-4f)
                break;   // sorted on lo_x: nothing further along can reach back
            if ((si.first > sj.first ? si.first : sj.first) != band)
                continue;   // met in an earlier band
            // Neighbours on one contour meet at their shared vertex, which is
            // not a crossing -- unless one runs back along the other (below).
            const bool neighbours = sj.a == si.b || sj.b == si.a || sj.a == si.a || sj.b == si.b;
            const Vec2 q = verts[(size_t)sj.a];
            const Vec2 s(verts[(size_t)sj.b].x - q.x, verts[(size_t)sj.b].y - q.y);
            const float qlo = q.y < q.y + s.y ? q.y : q.y + s.y;
            const float qhi = q.y > q.y + s.y ? q.y : q.y + s.y;
            if (qlo > hi_y + 1e-4f || qhi < lo_y - 1e-4f)
                continue;

            const float den = cross2(r, s);
            const Vec2  qp(q.x - p.x, q.y - p.y);
            // Along one line: both ends of the shorter within line_tol of the
            // line the longer is on. `den` alone cannot say so. Two sides of
            // turned tiles end to end, a shape's side lying along part of
            // another's: their points are worked out apart and `den` is a
            // rounding's worth off nothing, so the "crossing" was a point made
            // of rounding somewhere along the line -- past the end of one of
            // them, which was then led out to it and back, and a tile went
            // unfilled. And where a * b - c * d is one fused multiply-add
            // (arm64), it is not 0 for the very same numbers either
            // (review 2026-11-14c).
            const float rr = r.x * r.x + r.y * r.y, ss = s.x * s.x + s.y * s.y;
            const float d0 = rr >= ss ? cross2(qp, r) : cross2(qp, s);
            const float d1 = rr >= ss ? cross2(Vec2(qp.x + s.x, qp.y + s.y), r) : cross2(Vec2(qp.x - r.x, qp.y - r.y), s);
            const float ll = rr >= ss ? rr : ss;
            const bool  along = d0 * d0 <= line_tol2 * ll && d1 * d1 <= line_tol2 * ll;
            if (along || fabsf(den) < 1e-12f)
            {
                // Parallel. Running along one another -- two boxes side by
                // side, the long side of one against a shorter side of the
                // other -- each is cut where the other ends, so the stretch
                // they share is a piece of both, between the same two
                // vertices, and is judged as one (the duplicate goes below).
                // Left whole, the long side was judged by its middle alone:
                // kept or dropped from end to end, though the fill beside it
                // changes where the other box starts, and a winding fill of
                // the two lost most of one of them (2026-11-11).
                if (rr <= 0.0f || ss <= 0.0f)
                    continue;
                if (!along)
                    continue;   // side by side, a thousandth of a pixel or more apart
                const float ta = (qp.x * r.x + qp.y * r.y) / rr;
                const float tb = ((qp.x + s.x) * r.x + (qp.y + s.y) * r.y) / rr;
                const float lo = ta < tb ? ta : tb, hi = ta < tb ? tb : ta;
                if (hi <= eps || lo >= 1.0f - eps)
                {
                    // End to end, or apart. Two that are not neighbours and
                    // meet at their ends touch there (see below).
                    touch = touch || (!neighbours && hi >= -eps && lo <= 1.0f + eps);
                    continue;
                }
                // Neighbours too: a contour that goes out along a line and
                // comes back along it part of the way -- or is nothing but a
                // line there and back -- has pieces on top of one another like
                // any two contours side by side, and left whole they were
                // judged as edges of something.
                first_cut();
                if (ta > eps && ta < 1.0f - eps)
                    cuts[(size_t)i].push_back({ ta, sj.a });
                if (tb > eps && tb < 1.0f - eps)
                    cuts[(size_t)i].push_back({ tb, sj.b });
                const float ua = -(qp.x * s.x + qp.y * s.y) / ss;
                const float ub = ((r.x - qp.x) * s.x + (r.y - qp.y) * s.y) / ss;
                if (ua > eps && ua < 1.0f - eps)
                    cuts[(size_t)j].push_back({ ua, si.a });
                if (ub > eps && ub < 1.0f - eps)
                    cuts[(size_t)j].push_back({ ub, si.b });
                continue;
            }
            if (neighbours)
                continue;
            // An end of one lying on the other is where they meet, and is the
            // vertex there: two that run a hair from parallel into a corner
            // they share had their "crossing" worked out some thousandths of a
            // pixel short of it -- further than the merge below reaches -- and
            // the slivers that made took the whole shape with them
            // (review 2026-11-14c).
            {
                bool met = false;
                // `e`: the end, from the start of the segment `dir` (dd long, squared).
                const auto end_on = [&](Vec2 e, Vec2 dir, float dd, int seg, int vert) {
                    const float c = cross2(e, dir);
                    if (c * c > line_tol2 * dd)
                        return;
                    const float at    = (e.x * dir.x + e.y * dir.y) / dd;
                    const float slack = line_tol / sqrtf(dd);
                    if (at < -slack || at > 1.0f + slack)
                        return;
                    met = true;
                    if (at > eps && at < 1.0f - eps)
                    {
                        first_cut();
                        cuts[(size_t)seg].push_back({ at, vert });
                    }
                    else
                        touch = true;   // end on end: see below
                };
                if (rr > 0.0f)
                {
                    end_on(qp, r, rr, i, sj.a);
                    end_on(Vec2(qp.x + s.x, qp.y + s.y), r, rr, i, sj.b);
                }
                if (ss > 0.0f)
                {
                    end_on(Vec2(-qp.x, -qp.y), s, ss, j, si.a);
                    end_on(Vec2(r.x - qp.x, r.y - qp.y), s, ss, j, si.b);
                }
                if (met)
                    continue;
            }
            const float t = cross2(qp, s) / den;
            const float u = cross2(qp, r) / den;
            if (t < -eps || t > 1.0f + eps || u < -eps || u > 1.0f + eps)
                continue;

            const bool t_in = t > eps && t < 1.0f - eps;
            const bool u_in = u > eps && u < 1.0f - eps;
            if (!t_in && !u_in)
            {
                // End on end: the merge below joins them. Nothing is cut, but
                // the path touches itself here -- a contour through one point
                // twice, two contours corner to corner -- and ears cut from
                // such a ring leave part of it unpainted: it is walked into
                // contours that do not, like a path that crosses.
                touch = true;
                continue;
            }

            const int v = (int)verts.size();
            verts.push_back(Vec2(p.x + r.x * t, p.y + r.y * t));
            first_cut();
            if (t_in)
                cuts[(size_t)i].push_back({ t, v });
            if (u_in)
                cuts[(size_t)j].push_back({ u, v });
        }
    }
    }
    if (!crossed && touch)
        first_cut();
    if (!crossed)
        return false;

    // ---- points on top of one another are one vertex ------------------------
    std::vector<int> parent(verts.size());
    for (size_t i = 0; i < verts.size(); ++i)
        parent[i] = (int)i;
    {
        // Two points within tol of each other on both axes are one. Filed in
        // cells tol wide: two in one cell always are, and otherwise only a
        // neighbouring cell's can be. Sorted on x alone, the points of a
        // vertical run -- an outline's straight side cut many times -- were
        // all compared with one another (review 2026-11-08).
        // ...or, for a shape tens of thousands of pixels from the origin or
        // across (a long chart inside a Flickable), within a few of the steps
        // its furthest numbers go in: a crossing worked out from
        // each of the two segments it is on comes out a step apart there, two
        // steps are more than a thousandth 30 000 px out, and left as two
        // vertices they are an edge of no fill and a contour left open.
        // (line_tol, above: a crossing is between the points it was cut from.)
        const float  tol  = line_tol;
        const double cell = (double)tol;
        struct At
        {
            long long cx, cy;
            int       v;
        };
        std::vector<At> at(verts.size());
        for (size_t i = 0; i < verts.size(); ++i)
            at[i] = { (long long)floor((double)verts[i].x / cell), (long long)floor((double)verts[i].y / cell),
                      (int)i };
        const auto before = [](const At& a, const At& b) { return a.cx != b.cx ? a.cx < b.cx : a.cy < b.cy; };
        std::sort(at.begin(), at.end(), before);
        const auto join = [&](int a, int b) {
            const int ra = find_root(parent, a), rb = find_root(parent, b);
            if (ra == rb)
                return false;
            parent[(size_t)rb] = ra;
            return true;
        };
        const auto near = [&](int a, int b) {
            const Vec2 pa = verts[(size_t)a], pb = verts[(size_t)b];
            return fabsf(pb.x - pa.x) <= tol && fabsf(pb.y - pa.y) <= tol;
        };
        for (size_t g = 0; g < at.size();)
        {
            size_t e = g + 1;
            while (e < at.size() && at[e].cx == at[g].cx && at[e].cy == at[g].cy)
                ++e;
            for (size_t k = g + 1; k < e; ++k)
                join(at[g].v, at[k].v);
            // Half the neighbours, so each pair of cells is looked at once.
            static const int kNext[4][2] = { { 0, 1 }, { 1, -1 }, { 1, 0 }, { 1, 1 } };
            for (const int* d : kNext)
            {
                const At key{ at[g].cx + d[0], at[g].cy + d[1], 0 };
                size_t h = (size_t)(std::lower_bound(at.begin(), at.end(), key, before) - at.begin());
                if (h >= at.size() || at[h].cx != key.cx || at[h].cy != key.cy)
                    continue;
                bool one = find_root(parent, at[g].v) == find_root(parent, at[h].v);
                for (; !one && h < at.size() && at[h].cx == key.cx && at[h].cy == key.cy; ++h)
                    for (size_t k = g; k < e && !one; ++k)
                        if (near(at[k].v, at[h].v))
                            one = join(at[k].v, at[h].v) || true;
            }
            g = e;
        }
    }

    // ---- the pieces, and which of them bound the fill -----------------------
    struct Edge
    {
        int  from, to;
        bool used;
    };
    std::vector<Edge> edges;
    // Every piece of every segment first, the way its segment runs: they are
    // what the winding beside each of them is counted from.
    std::vector<PieceWinding::Piece> pieces;
    for (size_t k = 0; k < segs.size(); ++k)
    {
        std::vector<Cut>& c = cuts[k];
        std::sort(c.begin(), c.end(), [](const Cut& x, const Cut& y) { return x.t < y.t; });
        int prev = find_root(parent, segs[k].a);
        for (size_t m = 0; m <= c.size(); ++m)
        {
            const int next = find_root(parent, m < c.size() ? c[m].v : segs[k].b);
            if (next != prev)
            {
                const Vec2 a = verts[(size_t)prev], b = verts[(size_t)next];
                if (a.x != b.x || a.y != b.y)
                    pieces.push_back({ prev, next });
            }
            prev = next;
        }
    }
    {
        const PieceWinding winding(verts, pieces);
        for (size_t k = 0; k < pieces.size(); ++k)
        {
            int wl = 0, wr = 0;
            winding.sides(k, wl, wr);
            const bool fl = filled(wl, rule), fr = filled(wr, rule);
            if (fl != fr)
                edges.push_back(fl ? Edge{ pieces[k].a, pieces[k].b, false } : Edge{ pieces[k].b, pieces[k].a, false });
        }
    }

    // The same piece kept twice -- two contours running along one another --
    // is one boundary: each was turned to have the fill on its left, so they
    // run the same way. Kept twice, an even-odd fill of what comes out counted
    // it out again.
    std::sort(edges.begin(), edges.end(),
              [](const Edge& a, const Edge& b) { return a.from != b.from ? a.from < b.from : a.to < b.to; });
    edges.erase(std::unique(edges.begin(), edges.end(),
                            [](const Edge& a, const Edge& b) { return a.from == b.from && a.to == b.to; }),
                edges.end());

    // ---- walked into contours -----------------------------------------------
    std::vector<std::vector<int>> outgoing(verts.size());
    for (size_t k = 0; k < edges.size(); ++k)
        outgoing[(size_t)edges[k].from].push_back((int)k);

    out.clear();
    out.set_tolerance(in.tolerance());
    out.set_touching(true);   // at every crossing of `in`
    for (size_t k0 = 0; k0 < edges.size(); ++k0)
    {
        if (edges[k0].used)
            continue;
        const int start = edges[k0].from;
        out.move_to(verts[(size_t)start]);
        int k = (int)k0;
        for (size_t guard = 0; guard <= edges.size(); ++guard)
        {
            edges[(size_t)k].used = true;
            const int at = edges[(size_t)k].to;
            if (at == start)
                break;
            out.line_to(verts[(size_t)at]);

            // Of the ways on, the one that turns furthest left: with the fill
            // on the left, that hugs one region and leaves a second one
            // touching it at this point for a contour of its own, so no
            // contour that comes out touches itself.
            const Vec2 din(verts[(size_t)at].x - verts[(size_t)edges[(size_t)k].from].x,
                           verts[(size_t)at].y - verts[(size_t)edges[(size_t)k].from].y);
            int   best = -1;
            float best_turn = 0.0f;
            for (int cand : outgoing[(size_t)at])
            {
                if (edges[(size_t)cand].used)
                    continue;
                const Vec2 dout(verts[(size_t)edges[(size_t)cand].to].x - verts[(size_t)at].x,
                                verts[(size_t)edges[(size_t)cand].to].y - verts[(size_t)at].y);
                // y down: a positive cross is a clockwise turn on screen, which
                // is a right turn.
                const float turn = atan2f(cross2(din, dout), din.x * dout.x + din.y * dout.y);
                if (best < 0 || turn < best_turn)
                {
                    best      = cand;
                    best_turn = turn;
                }
            }
            if (best < 0)
                break;   // an open end: the arithmetic lost an edge; close here
            k = best;
        }
        out.close();
    }
    return true;
}

} // namespace dil
