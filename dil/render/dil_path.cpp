// DIL - paths. See dil_path.h.
//
// Three things live here, and a screen with no Shape in it links none of them:
//
//   * flattening -- curves become line segments, once, as the path is built;
//   * the stroker -- a polyline becomes a strip of triangles with a fringe on
//     its two long sides, and explicit geometry where it turns a corner or
//     stops;
//   * the tessellator -- a polygon, possibly concave and possibly with holes,
//     becomes triangles by ear clipping.
//
// The anti-aliasing is the draw list's: an opaque rail half a pixel inside the
// true outline and a clear one half a pixel outside it. Everything below is
// written in terms of `half_in` and `half_out` so that a corner piece meets the
// segment beside it exactly, with no seam between them.
#include "dil/render/dil_path.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace dil {

namespace {

constexpr float kPi = 3.14159265358979323846f;

inline uint32_t col_clear(uint32_t c) { return c & 0x00FFFFFFu; }
inline bool     invisible(uint32_t c) { return (c & 0xFF000000u) == 0; }

inline float len(Vec2 v) { return sqrtf(v.x * v.x + v.y * v.y); }

inline Vec2 unit(Vec2 v)
{
    const float d = len(v);
    return d > 0.0f ? Vec2(v.x / d, v.y / d) : Vec2(0.0f, 0.0f);
}

// The left-hand normal of a direction, with y pointing down the screen: the
// same sense the draw list's own outlines are built in.
inline Vec2 left_of(Vec2 d) { return Vec2(d.y, -d.x); }

inline float cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }

// Twice the signed area of a polygon: positive one way round, negative the
// other, and its sign is what says whether a contour is wound with or against
// the one holding it.
//
// Counted from the polygon's first point, not from the origin: the products
// of a shape 30 000 px along are of the order of 1e9, where a float's steps
// are 64 apart, and their sum had whatever sign the rounding left it -- a
// small contour of such a shape was taken for a hole and not filled (review
// 2026-11-13g).
float area2(const Vec2* p, int n)
{
    if (n < 3)
        return 0.0f;
    const Vec2 o = p[0];
    float      a = 0.0f;
    for (int i = n - 1, j = 0; j < n; i = j++)
        a += (p[i].x - o.x) * (p[j].y - o.y) - (p[j].x - o.x) * (p[i].y - o.y);
    return a;
}

} // namespace

//-----------------------------------------------------------------------------
// Building a path
//-----------------------------------------------------------------------------

void Path::clear()
{
    pts_.clear();
    starts_.clear();
    closed_.clear();
    dot_.clear();
    has_prev_anchor_ = false;
    touching_ = false;
}

int Path::contour_size(int i) const
{
    const int from = starts_[(size_t)i];
    const int to   = (size_t)i + 1 < starts_.size() ? starts_[(size_t)i + 1] : (int)pts_.size();
    return to - from;
}

void Path::bounds(Vec2& lo, Vec2& hi) const
{
    if (pts_.empty())
    {
        lo = hi = Vec2();
        return;
    }
    lo = hi = pts_[0];
    for (const Vec2& p : pts_)
    {
        lo.x = p.x < lo.x ? p.x : lo.x;
        lo.y = p.y < lo.y ? p.y : lo.y;
        hi.x = p.x > hi.x ? p.x : hi.x;
        hi.y = p.y > hi.y ? p.y : hi.y;
    }
}

namespace {

// Review 2026-11-14: a coordinate that is not a number. A PathLine whose x is
// a width over a count still 0, a Canvas lineTo(1 / 0, y): the point is left
// out, as an HTML canvas leaves out a call with such an argument. Taken, an
// infinite point gave the fill's bands a count no vector holds ("vector too
// long", uncaught), and a NaN made every comparison after it false.
inline bool is_number(float v) { return v - v == 0.0f; }
inline bool is_point(Vec2 p)   { return is_number(p.x) && is_number(p.y); }

} // namespace

void Path::start_if_needed()
{
    if (starts_.empty())
        move_to(Vec2(0.0f, 0.0f));
}

void Path::move_to(Vec2 p)
{
    if (!is_point(p))
        return;
    // A move straight after a move replaces it, as in SVG : a
    // contour that is nothing but its starting point is no contour. Without
    // this a ShapePath's (startX, startY) -- (0, 0) unless written -- was kept
    // as a one-point contour when a PathSvg's own "M" moved away from it, and
    // a round cap stroked it as a dot there.
    if (!starts_.empty() && (int)pts_.size() - starts_.back() == 1 && !closed_.back() && !dot_.back())
    {
        pts_.back() = p;
        return;
    }
    starts_.push_back((int)pts_.size());
    closed_.push_back(0);
    dot_.push_back(0);
    pts_.push_back(p);
}

void Path::line_to(Vec2 p)
{
    if (!is_point(p))
        return;
    start_if_needed();
    // A point on top of the last one is not a segment, and would give the
    // stroker a direction of nothing to work from.
    const Vec2 last = pts_.back();
    if (fabsf(p.x - last.x) < kSamePoint && fabsf(p.y - last.y) < kSamePoint)
    {
        // ...but a line of no length from where a contour starts is a dot.
        if ((int)pts_.size() - starts_.back() == 1)
            dot_.back() = 1;
        return;
    }
    pts_.push_back(p);
}

void Path::close()
{
    if (!closed_.empty())
        closed_.back() = 1;
}

namespace {

// How many segments a curve needs at a given tolerance. The bound is the usual
// one: the distance from a quadratic to its chord is at most half the distance
// from the control point to the chord's midpoint (the curve's own midpoint is
// halfway between the two), the error falls with the square of the segments,
// and a cubic is 3/4 of its larger second difference (Wang).
int curve_steps(float deviation, float tol)
{
    if (!(deviation > 0.0f))
        return 1;
    const float want = ceilf(sqrtf(deviation / tol));
    if (!(want >= 1.0f))
        return 1;
    return want > 200.0f ? 200 : (int)want;   // as a float first: a control point at 1e30 is no int
}

// The most a flattened curve may turn from one segment to the next, in
// radians. The tolerance above is about how far the points stray from the
// curve, which says nothing of a stroke's outer edge: where a curve bends
// tightly -- the top of a narrow loop, an arc a couple of pixels across -- a
// few segments are near enough, and they met at 60 or 90 degrees, which a wide
// stroke showed as flats (a bevel join) or points (a miter). Turning no more
// than this, each joint is one the stroker rounds (corner_stations()).
constexpr float kSmoothTurn = 0.5f;
// ...and the cosine of a little more than that, which is what the stroker
// asks the two segments' normals for.
constexpr float kSmoothJoint = 0.86f;   // cos(0.535)

// The curve from `t0` to `t1`, as one segment or, while its direction turns
// more than kSmoothTurn over it, as its two halves. `at` and `dir` are the
// curve and its derivative.
template <class At, class Dir, class Line>
void flatten_span(float t0, float t1, const At& at, const Dir& dir, const Line& line, int depth)
{
    if (depth < 10)
    {
        const Vec2  d0 = dir(t0), d1 = dir(t1);
        const float turn = fabsf(atan2f(d0.x * d1.y - d0.y * d1.x, d0.x * d1.x + d0.y * d1.y));
        const Vec2  a = at(t0), b = at(t1);
        // By the tangents at its ends, and to seven tenths of the turn: the
        // segments' own directions turn a little more than the tangents do
        // where the bend tightens along the span. Not where the curve stands
        // still (a control point on its end), and not below a five-hundredth
        // of a pixel, where the points' own rounding is most of the
        // direction: a turn that tight is a corner.
        if (turn > kSmoothTurn * 0.7f && len(d0) > 1.0e-4f && len(d1) > 1.0e-4f &&
            len(Vec2(b.x - a.x, b.y - a.y)) > 0.002f)
        {
            const float mid = (t0 + t1) * 0.5f;
            flatten_span(t0, mid, at, dir, line, depth + 1);
            flatten_span(mid, t1, at, dir, line, depth + 1);
            return;
        }
    }
    line(at(t1));
}

} // namespace

void Path::quad_to(Vec2 c, Vec2 p)
{
    if (!is_point(c) || !is_point(p))
        return;
    start_if_needed();
    const Vec2  a   = pts_.back();
    const Vec2  mid = Vec2((a.x + p.x) * 0.5f, (a.y + p.y) * 0.5f);
    const float dev = len(Vec2(c.x - mid.x, c.y - mid.y)) * 0.5f;
    const int   n   = curve_steps(dev, tol_);

    const auto at = [&](float t) {
        const float u = 1.0f - t;
        return Vec2(u * u * a.x + 2.0f * u * t * c.x + t * t * p.x, u * u * a.y + 2.0f * u * t * c.y + t * t * p.y);
    };
    const auto dir = [&](float t) {
        const float u = 1.0f - t;
        return Vec2(u * (c.x - a.x) + t * (p.x - c.x), u * (c.y - a.y) + t * (p.y - c.y));
    };
    const auto line = [&](Vec2 q) { line_to(q); };
    for (int i = 1; i <= n; ++i)
        flatten_span((float)(i - 1) / (float)n, (float)i / (float)n, at, dir, line, 0);
}

void Path::cubic_to(Vec2 c0, Vec2 c1, Vec2 p)
{
    if (!is_point(c0) || !is_point(c1) || !is_point(p))
        return;
    start_if_needed();
    const Vec2 a = pts_.back();

    // How sharply it bends, from the control polygon's second differences:
    // n even steps stray at most 3/4 of the larger over n^2 from the curve.
    // (The control points' distance off the chord missed a curve that runs
    // along the chord past its ends -- a hook or a loop -- and cut such a
    // curve too coarsely, by up to 28 px for a loop 200 px wide.)
    const float l0  = len(Vec2(a.x - 2.0f * c0.x + c1.x, a.y - 2.0f * c0.y + c1.y));
    const float l1  = len(Vec2(c0.x - 2.0f * c1.x + p.x, c0.y - 2.0f * c1.y + p.y));
    const float dev = (l0 > l1 ? l0 : l1) * 0.75f;
    const int   n   = curve_steps(dev, tol_);

    const auto at = [&](float t) {
        const float u = 1.0f - t;
        const float b0 = u * u * u, b1 = 3.0f * u * u * t, b2 = 3.0f * u * t * t, b3 = t * t * t;
        return Vec2(b0 * a.x + b1 * c0.x + b2 * c1.x + b3 * p.x, b0 * a.y + b1 * c0.y + b2 * c1.y + b3 * p.y);
    };
    const auto dir = [&](float t) {
        const float u = 1.0f - t;
        const float b0 = u * u, b1 = 2.0f * u * t, b2 = t * t;
        return Vec2(b0 * (c0.x - a.x) + b1 * (c1.x - c0.x) + b2 * (p.x - c1.x),
                    b0 * (c0.y - a.y) + b1 * (c1.y - c0.y) + b2 * (p.y - c1.y));
    };
    const auto line = [&](Vec2 q) { line_to(q); };
    for (int i = 1; i <= n; ++i)
        flatten_span((float)(i - 1) / (float)n, (float)i / (float)n, at, dir, line, 0);
}

void Path::arc_centre(Vec2 centre, float radius, float from_deg, float to_deg)
{
    if (!is_point(centre) || !is_number(radius) || !is_number(from_deg) || !is_number(to_deg))
        return;
    const float a0 = from_deg * kPi / 180.0f;
    const float a1 = to_deg * kPi / 180.0f;
    const float sweep = fabsf(a1 - a0);

    // The sagitta of one segment is r(1 - cos(step/2)); solving it for the
    // tolerance is what gives the step, and a half turn is the most one segment
    // may ever cover.
    float step = radius > tol_ ? 2.0f * acosf(1.0f - tol_ / radius) : kPi;
    if (!(step > 0.0001f))
        step = 0.0001f;
    if (step > kSmoothTurn)
        step = kSmoothTurn;   // see there: a small arc under a wide stroke
    int n = (int)ceilf(sweep / step);
    if (n < 1) n = 1;
    if (n > 512) n = 512;

    for (int i = 0; i <= n; ++i)
    {
        const float t = a0 + (a1 - a0) * ((float)i / (float)n);
        const Vec2  q(centre.x + cosf(t) * radius, centre.y + sinf(t) * radius);
        // Nothing to continue from: the arc's first point starts the contour
        // rather than being joined to wherever the path happened to be.
        if (i == 0 && starts_.empty())
            move_to(q);
        else
            line_to(q);
    }
}

void Path::arc_to(Vec2 to, float rx, float ry, float x_rotation_deg,
                  bool large_arc, bool sweep)
{
    if (!is_point(to) || !is_number(rx) || !is_number(ry) || !is_number(x_rotation_deg))
        return;
    start_if_needed();
    const Vec2 from = pts_.back();

    // An arc that ends where it starts is no arc at all (SVG F.6.2: it is
    // omitted). Worked through, it came out as a point on top of the last,
    // a segment of no length the stroker bulged at.
    if (fabsf(to.x - from.x) < kSamePoint && fabsf(to.y - from.y) < kSamePoint)
        return;

    rx = fabsf(rx);
    ry = fabsf(ry);
    if (rx < 1e-6f || ry < 1e-6f)
    {
        line_to(to);
        return;
    }

    // SVG's own endpoint-to-centre conversion, F.6.5 in the specification.
    const float phi = x_rotation_deg * kPi / 180.0f;
    const float cp = cosf(phi), sp = sinf(phi);
    const float dx2 = (from.x - to.x) * 0.5f, dy2 = (from.y - to.y) * 0.5f;
    const float x1 =  cp * dx2 + sp * dy2;
    const float y1 = -sp * dx2 + cp * dy2;

    // Radii too small to reach are scaled up until they just do, as SVG says.
    const float lam = (x1 * x1) / (rx * rx) + (y1 * y1) / (ry * ry);
    if (lam > 1.0f)
    {
        const float s = sqrtf(lam);
        rx *= s;
        ry *= s;
    }

    const float rxs = rx * rx, rys = ry * ry;
    float num = rxs * rys - rxs * y1 * y1 - rys * x1 * x1;
    const float den = rxs * y1 * y1 + rys * x1 * x1;
    if (num < 0.0f) num = 0.0f;
    float co = den > 0.0f ? sqrtf(num / den) : 0.0f;
    if (large_arc == sweep)
        co = -co;

    const float cx1 =  co * rx * y1 / ry;
    const float cy1 = -co * ry * x1 / rx;
    const Vec2  c   = Vec2(cp * cx1 - sp * cy1 + (from.x + to.x) * 0.5f,
                           sp * cx1 + cp * cy1 + (from.y + to.y) * 0.5f);

    const float ux = (x1 - cx1) / rx, uy = (y1 - cy1) / ry;
    const float vx = (-x1 - cx1) / rx, vy = (-y1 - cy1) / ry;

    const float a0 = atan2f(uy, ux);
    float       da = atan2f(ux * vy - uy * vx, ux * vx + uy * vy);
    if (!sweep && da > 0.0f)
        da -= 2.0f * kPi;
    else if (sweep && da < 0.0f)
        da += 2.0f * kPi;

    // Cut finely enough for the larger radius: the smaller one only ever
    // strays less.
    const float r = rx > ry ? rx : ry;
    float step = r > tol_ ? 2.0f * acosf(1.0f - tol_ / r) : kPi;
    if (!(step > 0.0001f))
        step = 0.0001f;
    if (step > kSmoothTurn)
        step = kSmoothTurn;
    int n = (int)ceilf(fabsf(da) / step);
    if (n < 1) n = 1;
    if (n > 512) n = 512;

    for (int i = 1; i <= n; ++i)
    {
        const float t = a0 + da * ((float)i / (float)n);
        const float ex = rx * cosf(t), ey = ry * sinf(t);
        line_to(Vec2(c.x + cp * ex - sp * ey, c.y + sp * ex + cp * ey));
    }
    // However well the arithmetic went, the arc ends where it was told to.
    pts_.back() = to;
}

//-----------------------------------------------------------------------------
// The stroker
//-----------------------------------------------------------------------------

namespace {

// One cross-section of the stroke: where its two opaque rails are and where the
// two clear ones outside them are. A corner is several of these at the same
// centre, turning on the outside and standing still on the inside -- which is
// what keeps the inner fringe from folding back over the stroke's own body.
struct Station
{
    Vec2 lo, li, ri, ro;   // left-clear, left-opaque, right-opaque, right-clear
};

// The averaged corner normal, lengthened by dividing by its own squared length
// so that the fringe stays a pixel wide however sharp the corner is. This is
// IM_FIXNORMAL2F, and the same clamp the draw list uses.
//
// Its length is 1/cos(half the turn), which is exactly the ratio a miter limit
// is written against. The clamp keeps a hairpin's fringe and the standing
// inner side of a corner from flying off the screen; a miter itself is decided
// on the unclamped length (corner_stations()), so `miterLimit` is exact.
Vec2 corner_normal(Vec2 n0, Vec2 n1)
{
    Vec2 m((n0.x + n1.x) * 0.5f, (n0.y + n1.y) * 0.5f);
    const float d2 = m.x * m.x + m.y * m.y;
    if (d2 > 0.000001f)
    {
        float inv = 1.0f / d2;
        if (inv > 100.0f)
            inv = 100.0f;
        m.x *= inv;
        m.y *= inv;
    }
    return m;
}

Station plain(Vec2 p, Vec2 n, float half_in, float half_out)
{
    Station s;
    s.lo = Vec2(p.x + n.x * half_out, p.y + n.y * half_out);
    s.li = Vec2(p.x + n.x * half_in,  p.y + n.y * half_in);
    s.ri = Vec2(p.x - n.x * half_in,  p.y - n.y * half_in);
    s.ro = Vec2(p.x - n.x * half_out, p.y - n.y * half_out);
    return s;
}

// How many steps a round join or cap of this radius needs to look round.
int round_steps(float radius, float sweep, float tol)
{
    float step = radius > tol ? 2.0f * acosf(1.0f - tol / radius) : kPi;
    if (!(step > 0.0001f))
        step = 0.0001f;
    int n = (int)ceilf(sweep / step);
    if (n < 1) n = 1;
    if (n > 64) n = 64;
    return n;
}

// The stations for a corner where the stroke turns. `outer_left` says which
// side the corner opens on; the other side stands still at the miter point,
// which is where the two inner rails would have met anyway -- when they meet
// on the segments. `reach` is the shorter of the two segments either side: an
// inner miter point further along them than that is past the far end of one,
// and stood there it is a spike out of the stroke (two flattened arcs meeting
// in a cusp, where the segments are a pixel or two). Then the inner side turns
// about the centre with the outer one, half a width out -- NanoVG's inner
// bevel -- over the segments' own ends, never past them by more than that.
void corner_stations(std::vector<Station>& out, Vec2 p, Vec2 n0, Vec2 n1,
                     float half_in, float half_out, Join join, float miter_limit,
                     float tol, float reach, bool miter_clip)
{
    // A joint that turns no more than a flattened curve's own do is rounded
    // whatever the join asked for: inside a curve that is what keeps a wide
    // stroke's outer edge within the curve's tolerance of the true one (the
    // stroke of the segments with round joints is the segments grown by half
    // the width, and growing moves nothing further apart), and at a corner
    // written that shallow a bevel or a miter is within a thirtieth of the
    // half width of the arc -- nothing one can see. A thin stroke's arc is
    // one step, so it costs a thin stroke nothing.
    if (join != Join::Round && n0.x * n1.x + n0.y * n1.y >= kSmoothJoint)
        join = Join::Round;
    const Vec2 m = corner_normal(n0, n1);
    // How far along the segments a point `k` half-widths out on the bisector
    // is: the bisector is k = 1 / cos(half the turn) long, so k sin = tan.
    auto along = [&](float k) { return half_out * sqrtf(fmaxf(k * k - 1.0f, 0.0f)); };

    // Which way the corner turns decides which pair of rails has a gap in it.
    // With y down, a positive cross between the two edge normals is a turn that
    // opens the left side; the right side is then the one on the inside of the
    // bend, which stands still.
    const bool left_outer = cross(n0, n1) > 0.0f;

    // The outer side's normals: from one edge's round to the other's.
    const Vec2 a = left_outer ? n0 : Vec2(-n0.x, -n0.y);
    const Vec2 b = left_outer ? n1 : Vec2(-n1.x, -n1.y);

    // A miter whose inner point is past the segments: its tip, on the outer
    // side, between the two ends (`tip`, as long as the miter is).
    bool tip = false;
    Vec2 tip_d;
    float tip_k = 1.0f;

    // A miter past the limit, cut off (StrokeStyle::miter_clip): its two
    // corners, each on the outer edge of a segment the limit's reach past
    // where that segment's outer edge ends -- the reference stroker's
    // limit: the pen's limit in widths, which is sqrt(ratio^2 - 1) half-widths.
    bool  cut = false;
    Vec2  cut_d0, cut_d1;
    float cut_k = 1.0f;

    if (join == Join::Miter)
    {
        // The true miter, unclamped: its length is 1/cos(half the turn), the
        // ratio `miterLimit` is written against, and a limit is honoured
        // exactly however large. corner_normal()'s cap at ten
        // half-widths only matters past a limit of ten, which the default (4)
        // never reaches; a hairpin turns its length to infinity and is beveled.
        Vec2 mt((n0.x + n1.x) * 0.5f, (n0.y + n1.y) * 0.5f);
        const float d2 = mt.x * mt.x + mt.y * mt.y;
        if (d2 > 1e-12f)
        {
            mt.x /= d2;
            mt.y /= d2;
            const float k = len(mt);
            if (k <= miter_limit)
            {
                if (along(k) <= reach)
                {
                    out.push_back(plain(p, mt, half_in, half_out));
                    return;
                }
                tip   = true;
                tip_k = k;
                tip_d = left_outer ? Vec2(mt.x / k, mt.y / k) : Vec2(-mt.x / k, -mt.y / k);
            }
            else if (miter_clip)
            {
                const float half  = (half_in + half_out) * 0.5f;
                const float lim   = sqrtf(fmaxf(miter_limit * miter_limit - 1.0f, 0.0f));   // in half-widths
                // The segments' directions, from their left normals; the outer
                // normals a and b are those or their opposites.
                const Vec2 d0(-n0.y, n0.x), d1(-n1.y, n1.x);
                const Vec2 oa = left_outer ? n0 : Vec2(-n0.x, -n0.y);
                const Vec2 ob = left_outer ? n1 : Vec2(-n1.x, -n1.y);
                const Vec2 c0(oa.x + d0.x * lim, oa.y + d0.y * lim);
                const Vec2 c1(ob.x - d1.x * lim, ob.y - d1.y * lim);
                const float l0 = len(c0), l1 = len(c1);
                if (l0 > 1e-6f && l1 > 1e-6f && half > 0.0f)
                {
                    cut    = true;
                    cut_d0 = Vec2(c0.x / l0, c0.y / l0);
                    cut_d1 = Vec2(c1.x / l1, c1.y / l1);
                    cut_k  = l0;   // both corners are as far out
                }
            }
        }
    }

    // The side that does not turn: a single point, repeated, so the quads on
    // that side of the corner have no area and nothing is drawn twice.
    //
    // Where the inner rails really meet, not corner_normal()'s point capped
    // at ten half-widths: at a hairpin of a few degrees the rails meet
    // further along than that, and stood at the capped point -- which is
    // between the rails, short of both -- each segment's inner edge ran
    // slanted from there to its far end and left a sliver of the stroke
    // unpainted between the two, up to half a width wide (review 2026-11-11,
    // the path fuzzer). The true point is never past `reach`, so it cannot fly
    // off; past it the inner side turns about the centre instead.
    // A line that doubles back exactly has rails that never meet: stood at
    // the corner itself, the inner half of the longer segment narrowed to
    // nothing over its whole length.
    Vec2 mi    = m;
    bool meets = false;
    {
        const Vec2  mt((n0.x + n1.x) * 0.5f, (n0.y + n1.y) * 0.5f);
        const float d2 = mt.x * mt.x + mt.y * mt.y;
        if (d2 > 1e-12f)
        {
            mi    = Vec2(mt.x / d2, mt.y / d2);
            meets = true;
        }
    }
    const bool stands = !tip && meets && along(len(mi)) <= reach;
    const Vec2 in_i = left_outer ? Vec2(p.x - mi.x * half_in,  p.y - mi.y * half_in)
                                 : Vec2(p.x + mi.x * half_in,  p.y + mi.y * half_in);
    const Vec2 in_o = left_outer ? Vec2(p.x - mi.x * half_out, p.y - mi.y * half_out)
                                 : Vec2(p.x + mi.x * half_out, p.y + mi.y * half_out);

    // One station: the outer side `k` half-widths out along `d`, the inner
    // side standing, or opposite `d` at half a width.
    auto station = [&](Vec2 d, float k) {
        Station s;
        const Vec2 oi(p.x + d.x * k * half_in,  p.y + d.y * k * half_in);
        const Vec2 oo(p.x + d.x * k * half_out, p.y + d.y * k * half_out);
        const Vec2 ii = stands ? in_i : Vec2(p.x - d.x * half_in,  p.y - d.y * half_in);
        const Vec2 io = stands ? in_o : Vec2(p.x - d.x * half_out, p.y - d.y * half_out);
        if (left_outer)
        {
            s.lo = oo; s.li = oi; s.ri = ii; s.ro = io;
        }
        else
        {
            s.lo = io; s.li = ii; s.ri = oi; s.ro = oo;
        }
        out.push_back(s);
    };

    if (tip)
    {
        station(a, 1.0f);
        station(tip_d, tip_k);
        station(b, 1.0f);
        return;
    }
    if (cut)
    {
        station(a, 1.0f);
        station(cut_d0, cut_k);
        station(cut_d1, cut_k);
        station(b, 1.0f);
        return;
    }

    float dot = a.x * b.x + a.y * b.y;
    dot = dot < -1.0f ? -1.0f : (dot > 1.0f ? 1.0f : dot);
    const float sweep = acosf(dot);

    const int steps = join == Join::Round ? round_steps(half_out, sweep, tol) : 1;
    // The way round that goes past the tip. A line that doubles back exactly
    // has no side to say so (the cross is 0, and `a` is then n0 turned over):
    // the other way round put the half disc back over the stroke and left the
    // end of it square.
    const float cr   = cross(a, b);
    const float turn = cr < 0.0f || (cr == 0.0f && !left_outer && dot < 0.0f) ? -sweep : sweep;

    for (int i = 0; i <= steps; ++i)
    {
        const float t  = turn * ((float)i / (float)steps);
        const float ct = cosf(t), st = sinf(t);
        station(Vec2(a.x * ct - a.y * st, a.x * st + a.y * ct), 1.0f);
    }
}

// The strip between consecutive stations: an opaque core and a fringe along
// each of its two long sides.
void emit_strip(DrawList& dl, const std::vector<Station>& st, bool closed, uint32_t col)
{
    const int n = (int)st.size();
    if (n < 2)
        return;

    const Vec2     uv   = draw_shared().white_uv;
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
// sides are. `away` points out of the stroke; `s` is half a fringe in from the
// end (stroke_path()), so the fade straddles it as the sides' do.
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
//
// `s` is the stroke's own station at that end, and the cap's flat side is its
// li - ri: the one edge the strip's last quad ends on, corner for corner. It
// was a fan about `p` between rails worked out again from an angle, so the
// flat side was two edges, p to each rail, against the strip's one; on the
// 1/256 pixel grid a rasteriser snaps corners to, `p` is not on that edge,
// and a pixel centre in the sliver between them was in neither triangle (a
// white dot in a chevron's cap whose 45 degree end put centres on that line)
// or in both (review 2026-11-15d). Now a fan about li over the same arc.
void emit_round_cap(DrawList& dl, const Station& s, Vec2 p, Vec2 n, Vec2 away,
                    float half_in, float half_out, float tol, uint32_t col)
{
    const Vec2     uv   = draw_shared().white_uv;
    const uint32_t colt = col_clear(col);
    const int      n_st = round_steps(half_out, kPi, tol);

    // From the left rail, round through `away`, to the right rail.
    const float a0 = atan2f(n.y, n.x);
    const float turn = cross(n, away) > 0.0f ? kPi : -kPi;

    const DrawIdx base = dl.vtx_index();
    dl.prim_reserve((size_t)n_st * 9, (size_t)(n_st + 1) * 2);
    for (int i = 0; i <= n_st; ++i)
    {
        if (i == 0)
        {
            dl.prim_vtx(s.li, uv, col);
            dl.prim_vtx(s.lo, uv, colt);
            continue;
        }
        if (i == n_st)
        {
            dl.prim_vtx(s.ri, uv, col);
            dl.prim_vtx(s.ro, uv, colt);
            continue;
        }
        const float t = a0 + turn * ((float)i / (float)n_st);
        const Vec2  d(cosf(t), sinf(t));
        dl.prim_vtx(Vec2(p.x + d.x * half_in,  p.y + d.y * half_in),  uv, col);
        dl.prim_vtx(Vec2(p.x + d.x * half_out, p.y + d.y * half_out), uv, colt);
    }
    for (int i = 0; i < n_st; ++i)
    {
        const DrawIdx a = base + (DrawIdx)(i * 2);
        const DrawIdx b = a + 2;
        if (i > 0)
        {
            dl.prim_idx(base); dl.prim_idx(a); dl.prim_idx(b);
        }
        dl.prim_idx(a); dl.prim_idx(b); dl.prim_idx(b + 1);
        dl.prim_idx(b + 1); dl.prim_idx(a + 1); dl.prim_idx(a);
    }
}

} // namespace

#ifdef DIL_SOFT
namespace {

// One piece of a stroke's outline into `pts`, wound the way every other piece
// is: the renderer fills where the pieces wind, and two that overlap wound
// opposite ways would cancel where they should cover.
void add_piece(std::vector<Vec2>& pts, std::vector<int>& sizes, const Vec2* r, int n)
{
    const float a = area2(r, n);
    if (n < 3 || a == 0.0f || !is_number(a))
        return;
    if (a > 0.0f)
        pts.insert(pts.end(), r, r + n);
    else
        for (int i = n - 1; i >= 0; --i)
            pts.push_back(r[i]);
    sizes.push_back(n);
}

void add_disc(std::vector<Vec2>& pts, std::vector<int>& sizes, Vec2 c, float radius, float tol)
{
    const int n = round_steps(radius, kPi * 2.0f, tol) < 8 ? 8 : round_steps(radius, kPi * 2.0f, tol);
    Vec2      r[64];
    for (int i = 0; i < n; ++i)
    {
        const float t = kPi * 2.0f * (float)i / (float)n;
        r[i] = Vec2(c.x + cosf(t) * radius, c.y + sinf(t) * radius);
    }
    add_piece(pts, sizes, r, n);
}

// A stroke as what it covers, in pieces: a rectangle a segment, and at each
// corner what the join adds outside them -- a disc, a wedge to the bevel, or
// to the miter's point while that is within the limit. Pieces overlap freely;
// filled together, where any of them winds, the stroke is covered once, so a
// translucent one is even over its corners and where it crosses itself.
void stroke_outline(DrawList& dl, const Path& p, uint32_t col, float width, const StrokeStyle& style)
{
    static thread_local std::vector<Vec2> pts, line;
    static thread_local std::vector<int>  sizes;
    pts.clear();
    sizes.clear();
    const float hw  = width * 0.5f;
    const float tol = p.tolerance();

    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const Vec2* src    = p.contour(ci);
        const int   n      = p.contour_size(ci);
        const bool  closed = p.contour_closed(ci);
        if (n < 1)
            continue;
        // Points on top of the one before have no direction to give.
        line.clear();
        for (int i = 0; i < n; ++i)
            if (line.empty() || fabsf(src[i].x - line.back().x) >= kSamePoint ||
                fabsf(src[i].y - line.back().y) >= kSamePoint)
                line.push_back(src[i]);
        if (closed && line.size() > 2 && fabsf(line.front().x - line.back().x) < kSamePoint &&
            fabsf(line.front().y - line.back().y) < kSamePoint)
            line.pop_back();
        const int m = (int)line.size();
        if (m < 2)
        {
            // A dot: only a round cap shows it (see below, the GPU build's).
            if (n == 1 && style.cap == Cap::Round && (closed || p.contour_dot(ci)))
                add_disc(pts, sizes, src[0], hw, tol);
            continue;
        }
        const bool loop = closed && m > 2;
        const int  segs = loop ? m : m - 1;
        auto dir = [&](int i) {
            const Vec2 a = line[(size_t)i], b = line[(size_t)((i + 1) % m)];
            Vec2       d(b.x - a.x, b.y - a.y);
            const float l = sqrtf(d.x * d.x + d.y * d.y);
            return l > 0.0f ? Vec2(d.x / l, d.y / l) : Vec2(1.0f, 0.0f);
        };
        for (int i = 0; i < segs; ++i)
        {
            Vec2       a = line[(size_t)i], b = line[(size_t)((i + 1) % m)];
            const Vec2 d = dir(i), nr(d.y * hw, -d.x * hw);
            if (!loop && style.cap == Cap::Square)
            {
                if (i == 0)
                    a = Vec2(a.x - d.x * hw, a.y - d.y * hw);
                if (i == segs - 1)
                    b = Vec2(b.x + d.x * hw, b.y + d.y * hw);
            }
            const Vec2 q[4] = { Vec2(a.x + nr.x, a.y + nr.y), Vec2(b.x + nr.x, b.y + nr.y), Vec2(b.x - nr.x, b.y - nr.y),
                                Vec2(a.x - nr.x, a.y - nr.y) };
            add_piece(pts, sizes, q, 4);
        }
        // The corners: every point of a loop, the inner ones of an open line.
        for (int j = loop ? 0 : 1; j < (loop ? m : m - 1); ++j)
        {
            const Vec2  c  = line[(size_t)j];
            const Vec2  d0 = dir((j + m - 1) % m), d1 = dir(j);
            const float cross = d0.x * d1.y - d0.y * d1.x, dot = d0.x * d1.x + d0.y * d1.y;
            if (fabsf(cross) < 1e-5f && dot > 0.0f)
                continue;   // straight on
            if (style.join == Join::Round)
            {
                add_disc(pts, sizes, c, hw, tol);
                continue;
            }
            // The side the corner opens on, and the two segments' rails' ends there.
            const float s = cross > 0.0f ? 1.0f : -1.0f;
            const Vec2  n0(d0.y * s, -d0.x * s), n1(d1.y * s, -d1.x * s);
            const Vec2  a(c.x + n0.x * hw, c.y + n0.y * hw), b(c.x + n1.x * hw, c.y + n1.y * hw);
            const float k = 1.0f + n0.x * n1.x + n0.y * n1.y;
            if (style.join == Join::Miter && k > 1e-4f && sqrtf(2.0f / k) <= style.miter_limit)
            {
                const Vec2 tip(c.x + (n0.x + n1.x) * hw / k, c.y + (n0.y + n1.y) * hw / k);
                const Vec2 q[4] = { c, a, tip, b };
                add_piece(pts, sizes, q, 4);
            }
            else
            {
                const Vec2 q[3] = { c, a, b };
                add_piece(pts, sizes, q, 3);
            }
        }
        if (!loop && style.cap == Cap::Round)
        {
            add_disc(pts, sizes, line.front(), hw, tol);
            add_disc(pts, sizes, line.back(), hw, tol);
        }
    }
    dl.add_path_fill(pts.data(), sizes.data(), (int)sizes.size(), col, false);
}

} // namespace
#endif

void stroke_path(DrawList& dl, const Path& p, uint32_t col, const StrokeStyle& style)
{
    if (invisible(col) || !(style.width > 0.0f) || !is_number(style.width) || p.empty())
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

#ifdef DIL_SOFT
    // The software renderer: the stroke's outline, filled (stroke_outline()).
    stroke_outline(dl, p, col, width, style);
    return;
#endif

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
            // two half-discs back to back. One that is only where a move went
            // -- a path that ends in a PathMove, a moveTo with nothing drawn
            // from it -- is no line at all and shows nothing, as in
            // SVG (it was a dot too).
            if (n == 1 && style.cap == Cap::Round && (closed || p.contour_dot(ci)))
            {
                // Two halves on one edge: the second's station is the first's
                // turned over, the same four points.
                const Station one = plain(src[0], Vec2(1.0f, 0.0f), half_in, half_out);
                Station       two;
                two.lo = one.ro; two.li = one.ri; two.ri = one.li; two.ro = one.lo;
                emit_round_cap(dl, one, src[0], Vec2(1.0f, 0.0f), Vec2(0.0f, 1.0f),
                               half_in, half_out, tol, col);
                emit_round_cap(dl, two, src[0], Vec2(-1.0f, 0.0f), Vec2(0.0f, -1.0f),
                               half_in, half_out, tol, col);
            }
            continue;
        }

        line.assign(src, src + n);
        // A closed contour written with its last point on top of its first has
        // one segment of no length in it, which has no direction.
        if (closed && n > 2 &&
            fabsf(line[0].x - line[(size_t)n - 1].x) < kSamePoint &&
            fabsf(line[0].y - line[(size_t)n - 1].y) < kSamePoint)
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

        // A flat or square end fades across the end as the sides fade across
        // theirs: half the fringe inside it, half out (emit_end_fringe() fades
        // out from the station), so a dash L long inks L and not L and a pixel
        // -- which greyed out the gap of a dotted line. Never more than a
        // little under half the end segment, which keeps its direction.
        if (!closed && style.cap != Cap::Round)
        {
            auto pull_in = [&](size_t at, size_t toward) {
                const Vec2  d(line[toward].x - line[at].x, line[toward].y - line[at].y);
                const float l = len(d);
                if (!(l > 0.0f))
                    return;
                const float k = fminf(aa * 0.5f, l * 0.45f) / l;
                line[at] = Vec2(line[at].x + d.x * k, line[at].y + d.y * k);
            };
            pull_in(0, 1);
            pull_in((size_t)n - 1, (size_t)n - 2);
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
            {
                const Vec2  at   = line[(size_t)i];
                const Vec2  prev = line[(size_t)(i ? i - 1 : n - 1)];
                const Vec2  next = line[(size_t)(i + 1 == n ? 0 : i + 1)];
                const float reach = fminf(len(Vec2(at.x - prev.x, at.y - prev.y)),
                                          len(Vec2(next.x - at.x, next.y - at.y)));
                corner_stations(st, at, left_of(d_prev), left_of(d_next),
                                half_in, half_out, style.join, style.miter_limit, tol, reach,
                                style.miter_clip);
            }
        }

        emit_strip(dl, st, closed, col);

        if (!closed && !st.empty())
        {
            const Vec2 back  = unit(Vec2(line[0].x - line[1].x, line[0].y - line[1].y));
            const Vec2 ahead = unit(Vec2(line[(size_t)n - 1].x - line[(size_t)n - 2].x,
                                         line[(size_t)n - 1].y - line[(size_t)n - 2].y));
            if (style.cap == Cap::Round)
            {
                emit_round_cap(dl, st.front(), line[0], left_of(Vec2(-back.x, -back.y)), back,
                               half_in, half_out, tol, col);
                emit_round_cap(dl, st.back(), line[(size_t)n - 1], left_of(ahead), ahead,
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
    bool              skip = false;   // filled on both sides: no edge at all
    int               into = -1;      // the ring this one is a hole in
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

inline bool same_point(Vec2 a, Vec2 b)
{
    return fabsf(a.x - b.x) < 1e-4f && fabsf(a.y - b.y) < 1e-4f;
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
//
// Only a reflex vertex can sit inside an ear of a simple polygon, so the
// containment test walks the reflex vertices alone -- for a convex or
// nearly-convex outline (a circle, the LoadingIndicator's lobed morphs, an
// arc) that is a handful of points rather than all of them, and the clip
// drops from quadratic to about linear (controls audit 2026-10-18).
//
// False when it went round the whole ring without finding an ear -- a ring
// that crosses itself, or one whose points sit on one another in a way the
// test for an ear does not see through. `tris` is then not to be drawn:
// fill_path() cuts such a ring by scan_fill() instead.
bool ear_clip(const std::vector<Vec2>& poly, std::vector<int>& tris)
{
    const int n = (int)poly.size();
    if (n < 3)
        return true;

    // Scratch kept across calls: a Shape animating its path fills every
    // frame, and these grew and shrank with it (P12's pattern).
    //
    // The live vertices are a ring of links, and the search for the next ear
    // goes on from where the last one was cut rather than from the first
    // vertex again: walked from the start each time, every vertex before the
    // cut was asked again after each cut, and the containment test walked every
    // live vertex for the few reflex ones among them -- cubic for an outline
    // with many reflex corners, 160 ms for a Canvas-plotted area of 8000
    // points, filled every frame it is drawn (review 2026-11-05d).
    static thread_local std::vector<int>  prev, next, reflex_ids;
    static thread_local std::vector<char> reflex;
    prev.resize((size_t)n);
    next.resize((size_t)n);
    for (int i = 0; i < n; ++i)
    {
        prev[(size_t)i] = i == 0 ? n - 1 : i - 1;
        next[(size_t)i] = i + 1 == n ? 0 : i + 1;
    }

    int remaining = n;

    // Whether the vertex poly[id] is reflex (or flat) between its live
    // neighbours, kept up to date as vertices are cut away. Cutting an ear
    // only narrows its neighbours' corners, so a vertex leaves the reflex list
    // and no convex one joins it -- except one cut down to flat, which is
    // flagged as reflex is, and added.
    reflex.assign((size_t)n, 0);
    reflex_ids.clear();
    auto classify = [&](int id) {
        const bool was = reflex[(size_t)id] != 0;
        const bool now = tri_area2(poly[(size_t)prev[(size_t)id]], poly[(size_t)id], poly[(size_t)next[(size_t)id]]) <= 0.0f;
        reflex[(size_t)id] = now ? 1 : 0;
        if (now && !was)
            reflex_ids.push_back(id);
    };
    for (int i = 0; i < n; ++i)
        classify(i);

    // With many reflex vertices, a grid over them, so an ear is tested against
    // those under its bounding box rather than against all of them. A vertex
    // made reflex later (cut down to flat) goes on `reflex_ids` past `gridded`,
    // and is walked along with what the grid finds.
    static thread_local std::vector<int> cell_start, cell_items;
    const size_t gridded = reflex_ids.size();
    int          gw      = 0;
    float        gx0 = 0.0f, gy0 = 0.0f, gsx = 0.0f, gsy = 0.0f;
    if (gridded > 64)
    {
        Vec2 lo = poly[0], hi = poly[0];
        for (const Vec2& q : poly)
        {
            lo.x = q.x < lo.x ? q.x : lo.x;
            lo.y = q.y < lo.y ? q.y : lo.y;
            hi.x = q.x > hi.x ? q.x : hi.x;
            hi.y = q.y > hi.y ? q.y : hi.y;
        }
        gw = (int)sqrtf((float)gridded);
        gw = gw < 1 ? 1 : (gw > 256 ? 256 : gw);
        gx0 = lo.x;
        gy0 = lo.y;
        gsx = hi.x > lo.x ? (float)gw / (hi.x - lo.x) : 0.0f;
        gsy = hi.y > lo.y ? (float)gw / (hi.y - lo.y) : 0.0f;
        cell_start.assign((size_t)gw * (size_t)gw + 1, 0);
        cell_items.resize(gridded);
        auto cell_of = [&](Vec2 q) {
            int cx = (int)((q.x - gx0) * gsx), cy = (int)((q.y - gy0) * gsy);
            cx = cx < 0 ? 0 : (cx >= gw ? gw - 1 : cx);
            cy = cy < 0 ? 0 : (cy >= gw ? gw - 1 : cy);
            return cy * gw + cx;
        };
        for (size_t k = 0; k < gridded; ++k)
            ++cell_start[(size_t)cell_of(poly[(size_t)reflex_ids[k]]) + 1];
        for (size_t k = 1; k < cell_start.size(); ++k)
            cell_start[k] += cell_start[k - 1];
        static thread_local std::vector<int> fill;
        fill.assign(cell_start.begin(), cell_start.end() - 1);
        for (size_t k = 0; k < gridded; ++k)
            cell_items[(size_t)fill[(size_t)cell_of(poly[(size_t)reflex_ids[k]])]++] = reflex_ids[k];
    }

    // A polygon that cannot be cut must still stop. 64-bit: n * n overflowed
    // an int past 46340 points (a plotted Canvas line), went negative, and the
    // whole contour was fanned instead of clipped.
    long long guard  = (long long)n * (long long)n + 16;
    int       ib     = 0;
    int       missed = 0;   // vertices asked since the last cut
    size_t    dropped = 0;  // reflex_ids that are no longer reflex
    while (remaining > 3 && guard-- > 0)
    {
        if (missed >= remaining)
        {
            // Round the whole ring without a cut: self-intersecting, or
            // degenerate. Fanning what is left painted outside the shape and
            // parts of it twice (2026-11-11): the caller cuts it another way.
            return false;
        }
        const int  ia = prev[(size_t)ib];
        const int  ic = next[(size_t)ib];
        const Vec2 a = poly[(size_t)ia], b = poly[(size_t)ib], c = poly[(size_t)ic];

        auto blocks = [&](int ik) {
            if (!reflex[(size_t)ik])
                return false;   // cut away, or convex now: a convex vertex cannot be inside an ear
            if (ik == ia || ik == ib || ik == ic)
                return false;
            // A vertex sitting exactly on one of the ear's corners does not
            // block it: a hole bridged into the ring around it walks the
            // bridge twice, so two of these points are the same point, and
            // taking them for obstructions would stall the clipping and
            // fall back to a fan over the whole thing.
            const Vec2 q = poly[(size_t)ik];
            if (same_point(q, a) || same_point(q, b) || same_point(q, c))
                return false;
            return point_in_tri(q, a, b, c);
        };
        // A flat vertex between its neighbours -- one of a straight run of
        // points, as a side cut many times has -- holds no area: it goes, with
        // nothing drawn. Kept, it was never an ear, and the run lay on the
        // edge of the ear past its ends, which it blocked; once nothing else
        // was left the clipping stalled and the rest was fanned from wherever
        // it stood, painting parts of it twice (review 2026-11-08).
        if (reflex[(size_t)ib] && tri_area2(a, b, c) == 0.0f &&
            (a.x - b.x) * (c.x - b.x) + (a.y - b.y) * (c.y - b.y) < 0.0f)
        {
            next[(size_t)ia] = ic;
            prev[(size_t)ic] = ia;
            reflex[(size_t)ib] = 0;
            ++dropped;
            --remaining;
            const bool ra = reflex[(size_t)ia] != 0, rc = reflex[(size_t)ic] != 0;
            classify(ia);
            classify(ic);
            dropped += (ra && !reflex[(size_t)ia]) + (rc && !reflex[(size_t)ic]);
            ib     = ic;
            missed = 0;
            continue;
        }
        bool clear = !reflex[(size_t)ib];   // reflex, or flat: not an ear
        if (clear && gw > 0)
        {
            const float x0 = fminf(a.x, fminf(b.x, c.x)), x1 = fmaxf(a.x, fmaxf(b.x, c.x));
            const float y0 = fminf(a.y, fminf(b.y, c.y)), y1 = fmaxf(a.y, fmaxf(b.y, c.y));
            auto span = [gw](float v) { const int k = (int)v; return k < 0 ? 0 : (k >= gw ? gw - 1 : k); };
            const int cx0 = span((x0 - gx0) * gsx), cx1 = span((x1 - gx0) * gsx);
            const int cy0 = span((y0 - gy0) * gsy), cy1 = span((y1 - gy0) * gsy);
            for (int cy = cy0; clear && cy <= cy1; ++cy)
                for (int cx = cx0; clear && cx <= cx1; ++cx)
                {
                    const size_t cell = (size_t)cy * (size_t)gw + (size_t)cx;
                    for (int k = cell_start[cell]; clear && k < cell_start[cell + 1]; ++k)
                        if (blocks(cell_items[(size_t)k]))
                            clear = false;
                }
            for (size_t k = gridded; clear && k < reflex_ids.size(); ++k)
                if (blocks(reflex_ids[k]))
                    clear = false;
        }
        else
        {
            for (size_t k = 0; clear && k < reflex_ids.size(); ++k)
                if (blocks(reflex_ids[k]))
                    clear = false;
        }
        if (!clear)
        {
            ib = ic;
            ++missed;
            continue;
        }

        tris.push_back(ia);
        tris.push_back(ib);
        tris.push_back(ic);
        next[(size_t)ia] = ic;
        prev[(size_t)ic] = ia;
        reflex[(size_t)ib] = 0;   // gone: never asked about again
        --remaining;
        // The cut vertex's neighbours span a new corner: reclassify them.
        const bool ra = reflex[(size_t)ia] != 0, rc = reflex[(size_t)ic] != 0;
        classify(ia);
        classify(ic);
        dropped += (ra && !reflex[(size_t)ia]) + (rc && !reflex[(size_t)ic]);
        if (gw == 0 && dropped > 64 && dropped * 2 > reflex_ids.size())
        {
            size_t w = 0;
            for (int id : reflex_ids)
                if (reflex[(size_t)id])
                    reflex_ids[w++] = id;
            reflex_ids.resize(w);
            dropped = 0;
        }
        ib     = ic;
        missed = 0;
    }
    for (int k = 1, at = next[(size_t)ib]; k + 1 < remaining; ++k, at = next[(size_t)at])
    {
        tris.push_back(ib);
        tris.push_back(at);
        tris.push_back(next[(size_t)at]);
    }
    return guard >= 0;
}

// Whether every edge of `poly` -- a ring wound the way area2 reports positive
// -- is seen from the mean of its points, going round it once: then a fan from
// there is the ring exactly, each part of it once (a circle, a rounded box, a
// cog, a flower, anything convex). No edge of such a ring can cross another,
// and none needs asking whether a point lies in its ear.
//
// Every edge turning the same way about `c` is not enough by itself: a
// five-pointed star drawn in one stroke does that and goes round twice, so
// the turns are counted where the edges pass the line going right from `c`.
bool seen_from_middle(const std::vector<Vec2>& poly, Vec2& c)
{
    const size_t n = poly.size();
    if (n < 3)
        return false;
    double sx = 0.0, sy = 0.0;
    for (const Vec2& q : poly)
    {
        sx += q.x;
        sy += q.y;
    }
    const double cx = sx / (double)n, cy = sy / (double)n;
    int turns = 0;
    for (size_t i = n - 1, j = 0; j < n; i = j++)
    {
        const double ax = poly[i].x - cx, ay = poly[i].y - cy;
        const double bx = poly[j].x - cx, by = poly[j].y - cy;
        if (!(ax * by - ay * bx > 0.0))
            return false;
        if (ay < 0.0 && by >= 0.0)
            ++turns;
    }
    c = Vec2((float)cx, (float)cy);
    return turns == 1;
}

// The fill of closed rings cut into trapezoids, a band of y at a time: between
// two neighbouring heights at which some ring has a point, every edge runs
// straight through, so the edges sorted on x pair up into the spans that are
// filled. Filled is where the rings wind positively -- an outline wound the
// way area2 reports positive, a hole in it the other way, as fill_path() turns
// them. `out` gets three corners per triangle.
//
// What ear clipping cannot do: rings that touch one another or themselves at a
// point (every crossing of a path, once split_crossings() has cut it there, is
// a corner of two rings), a hole bridged through such a point, and a ring the
// half-pixel inset folded over at a sharp tip. An ear tested against "no other
// point inside it" was taken with a point of the same ring on its corner, and
// the fill came out with areas beside the shape painted and others painted
// twice -- one random star in fifty (2026-11-11). Here nothing is asked of
// the rings but their edges. More triangles than ears make, so only where
// ears do not do.
void scan_fill_bands(const std::vector<const std::vector<Vec2>*>& rings, std::vector<Vec2>& out)
{
    struct Edge
    {
        float x0, y0, x1, y1;   // y0 < y1
        int   w;
    };
    struct Cross
    {
        float xt, xb;
        int   w;
        int   e;   // which edge
    };
    // A span that has been filled since `y`, where it was xl..xr wide, and is
    // not written yet: it goes on down while the same two edges bound it.
    struct Open
    {
        int   le, re;
        float y, xl, xr;
        bool  kept;
    };
    static thread_local std::vector<Edge>  es;
    static thread_local std::vector<float> ys;
    static thread_local std::vector<int>   active;
    static thread_local std::vector<Cross> xs;
    static thread_local std::vector<std::pair<float, float>> pieces;
    static thread_local std::vector<Open> open, begun;
    static thread_local std::vector<int>  open_at;   // by left edge: its place in `open`, plus one
    es.clear();
    ys.clear();
    active.clear();
    for (const std::vector<Vec2>* r : rings)
    {
        const size_t n = r->size();
        if (n < 3)
            continue;
        for (size_t i = n - 1, j = 0; j < n; i = j++)
        {
            const Vec2 a = (*r)[i], b = (*r)[j];
            ys.push_back(b.y);
            if (a.y < b.y)
                es.push_back({ a.x, a.y, b.x, b.y, -1 });
            else if (b.y < a.y)
                es.push_back({ b.x, b.y, a.x, a.y, 1 });
        }
    }
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    std::sort(es.begin(), es.end(), [](const Edge& a, const Edge& b) { return a.y0 < b.y0; });

    // A span is one trapezoid from where its two edges first bound it to where
    // one of them ends or another edge comes between them, not a trapezoid for
    // every band it runs through: cut at every height at which any ring has a
    // point, the fill of a ring of n points was n bands of up to n spans each
    // -- a quarter of a million triangles for an area chart of 1000 samples,
    // two million for 4000 (review 2026-11-13d). The edges are straight, so
    // the trapezoids put end to end were the one trapezoid anyway.
    open.clear();
    open_at.assign(es.size(), 0);
    auto edge_x = [&](int i, float y) {
        const Edge& e = es[(size_t)i];
        return y <= e.y0 ? e.x0 : y >= e.y1 ? e.x1 : e.x0 + (e.x1 - e.x0) * ((y - e.y0) / (e.y1 - e.y0));
    };
    auto trapezoid = [&](Vec2 lt, Vec2 rt, Vec2 rb, Vec2 lb) {
        if (rt.x > lt.x)
        {
            out.push_back(lt);
            out.push_back(rt);
            out.push_back(rb);
        }
        if (rb.x > lb.x)
        {
            out.push_back(lt);
            out.push_back(rb);
            out.push_back(lb);
        }
    };
    auto close = [&](const Open& s, float y) {
        if (y > s.y)
            trapezoid(Vec2(s.xl, s.y), Vec2(s.xr, s.y), Vec2(edge_x(s.re, y), y), Vec2(edge_x(s.le, y), y));
        open_at[(size_t)s.le] = 0;
    };
    auto close_all = [&](float y) {
        for (const Open& s : open)
            close(s, y);
        open.clear();
    };

    size_t next = 0;
    for (size_t k = 0; k + 1 < ys.size(); ++k)
    {
        const float y0 = ys[k], y1 = ys[k + 1];
        size_t      keep = 0;
        for (size_t i = 0; i < active.size(); ++i)
            if (es[(size_t)active[i]].y1 > y0)
                active[keep++] = active[i];
        active.resize(keep);
        while (next < es.size() && es[next].y0 <= y0)
        {
            if (es[next].y1 > y0)
                active.push_back((int)next);
            ++next;
        }
        if (active.size() < 2)
        {
            close_all(y0);
            continue;
        }

        // The band, or the pieces of it between the heights at which two of
        // its edges cross: rings that only meet at their points have none,
        // but these are inset rings, and half a pixel in -- ten times that at
        // a sharp corner -- one reaches across another, or across itself,
        // where neither has a point. Paired up in the order of their middles,
        // edges that cross made a span that was a bow tie: part of the shape
        // unpainted and as much beside it painted (review 2026-11-11, the
        // path fuzzer). The last piece asked for is the next one cut.
        pieces.clear();
        pieces.push_back({ y0, y1 });
        int  cuts  = 0;
        bool whole = true;   // not cut: its spans may be the band above's, going on
        while (!pieces.empty())
        {
            const float p0 = pieces.back().first, p1 = pieces.back().second;
            pieces.pop_back();
            xs.clear();
            for (int i : active)
            {
                const Edge& e = es[(size_t)i];
                // An end of the edge is that end exactly: two edges that meet at a
                // point leave no sliver between them.
                const float h  = e.y1 - e.y0;
                const float xt = p0 <= e.y0 ? e.x0 : e.x0 + (e.x1 - e.x0) * ((p0 - e.y0) / h);
                const float xb = p1 >= e.y1 ? e.x1 : e.x0 + (e.x1 - e.x0) * ((p1 - e.y0) / h);
                xs.push_back({ xt, xb, e.w, i });
            }
            // In the order of their middles, which is their order all the way
            // down when none cross. Two neighbours the other way round at the
            // top or at the bottom cross in between (when any two do, two
            // neighbours do), and the piece is cut there: by more than a
            // float's noise only, as two edges that cross at the piece's own
            // end -- where the last cut was made -- come out either way round
            // there. Never more cuts than there can be crossings.
            std::sort(xs.begin(), xs.end(), [](const Cross& a, const Cross& b) {
                const float ma = a.xt + a.xb, mb = b.xt + b.xb;
                return ma != mb ? ma < mb : a.xt < b.xt;
            });
            if (cuts < (int)(active.size() * active.size()))
            {
                const float tol = 0.0005f;
                float       at  = p0;
                for (size_t i = 0; i + 1 < xs.size(); ++i)
                {
                    const float top = xs[i + 1].xt - xs[i].xt, bottom = xs[i + 1].xb - xs[i].xb;
                    if ((top < -tol && bottom > 0.0f) || (bottom < -tol && top > 0.0f))
                    {
                        const float ym = p0 + (p1 - p0) * (top / (top - bottom));
                        if (ym > p0 && ym < p1)
                        {
                            at = ym;
                            break;
                        }
                    }
                }
                if (at > p0)
                {
                    ++cuts;
                    if (whole)
                        close_all(y0);   // edges cross in this band: its pieces are written as they are
                    whole = false;
                    pieces.push_back({ at, p1 });
                    pieces.push_back({ p0, at });
                    continue;
                }
            }
            int   w = 0;
            Cross left{};
            begun.clear();
            for (const Cross& x : xs)
            {
                const int was = w;
                w += x.w;
                if (was <= 0 && w > 0)
                    left = x;
                else if (was > 0 && w <= 0)
                {
                    if (!whole)
                    {
                        trapezoid(Vec2(left.xt, p0), Vec2(x.xt, p0), Vec2(x.xb, p1), Vec2(left.xb, p1));
                        continue;
                    }
                    // Between the two edges a span above lies between: it goes on.
                    const int at = open_at[(size_t)left.e];
                    if (at > 0 && open[(size_t)at - 1].re == x.e && !open[(size_t)at - 1].kept)
                        open[(size_t)at - 1].kept = true;
                    else
                        begun.push_back({ left.e, x.e, p0, left.xt, x.xt, false });
                }
            }
            if (whole)
            {
                // What did not go on ends at the top of this band.
                size_t kept_n = 0;
                for (size_t i = 0; i < open.size(); ++i)
                {
                    if (!open[i].kept)
                    {
                        close(open[i], y0);
                        continue;
                    }
                    open[i].kept = false;
                    open[kept_n++] = open[i];
                }
                open.resize(kept_n);
                open.insert(open.end(), begun.begin(), begun.end());
                for (size_t i = 0; i < open.size(); ++i)
                    open_at[(size_t)open[i].le] = (int)i + 1;
            }
        }
    }
    if (!ys.empty())
        close_all(ys.back());
}

// The same fill by a sweep down the rings: the edges a height crosses are kept
// in a row, left to right, and only what changes at a height is looked at --
// an edge starting or ending there, two neighbours crossing -- with the spans
// either side of it. scan_fill_bands() above asks every edge in the row at
// every height any ring has a point, and again at every crossing: the square
// of the points for a shape with many edges side by side, a quarter of a
// second for an area chart of 4000 samples (review 2026-11-13e). Here the
// work goes with the points and the crossings, and a span is still one
// trapezoid for as long as the same two edges bound it.
//
// Between two heights at which anything happens the row's order holds: it is
// the order of the edges half way to the next such height, and two neighbours
// that would have changed places before then make that height the next one.
// Neighbours that change places by less than `kSliver` are left as they are,
// as the bands leave them.
//
// False when it gave up (crossings without end: numbers that do not add up),
// with `out` as it found it: the caller fills by bands instead.
bool sweep_fill(const std::vector<const std::vector<Vec2>*>& rings, std::vector<Vec2>& out)
{
    struct Edge
    {
        float x0, y0, x1, y1;   // y0 < y1
        int   w;
    };
    struct Span
    {
        int   le, re;
        float y, xl, xr;
        bool  keep, live;
    };
    struct Cross
    {
        float y;
        int   a, b;
        bool  operator<(const Cross& o) const { return y > o.y; }   // the lowest y first
    };
    static thread_local std::vector<Edge>  es;
    static thread_local std::vector<int>   by_start, by_end, row, span_left, olds, gone, come, free_spans;
    static thread_local std::vector<float> keys, due_y;
    static thread_local std::vector<int>   due_with, wind_left, span_right, in_reach, pairs, going;
    // Where along the row something happens at a height: an edge that ends
    // or one of two that cross, at `at`; or `come`, an edge that starts and
    // goes in before the one at `at`.
    // `w` is what it adds to the count of windings to its right: an edge that
    // starts adds its own, one that ends takes its own away, two that cross
    // nothing. An end and a start at one point come to nothing between them;
    // the two ends of a level edge (which is not in the row) do not, and
    // everything from one to the other is filled differently below.
    struct Spot
    {
        int at, come, w;
    };
    static thread_local std::vector<Spot> spots;
    static thread_local std::vector<Span>  spans;
    static thread_local std::vector<Cross> heap;
    es.clear();
    for (const std::vector<Vec2>* r : rings)
    {
        const size_t n = r->size();
        if (n < 3)
            continue;
        for (size_t i = n - 1, j = 0; j < n; i = j++)
        {
            const Vec2 a = (*r)[i], b = (*r)[j];
            if (a.y < b.y)
                es.push_back({ a.x, a.y, b.x, b.y, -1 });
            else if (b.y < a.y)
                es.push_back({ b.x, b.y, a.x, a.y, 1 });
        }
    }
    const int E = (int)es.size();
    if (E < 2)
        return true;
    const size_t out_was = out.size();

    by_start.resize((size_t)E);
    by_end.resize((size_t)E);
    for (int i = 0; i < E; ++i)
        by_start[(size_t)i] = by_end[(size_t)i] = i;
    std::sort(by_start.begin(), by_start.end(), [](int a, int b) { return es[(size_t)a].y0 < es[(size_t)b].y0; });
    std::sort(by_end.begin(), by_end.end(), [](int a, int b) { return es[(size_t)a].y1 < es[(size_t)b].y1; });
    row.clear();
    spans.clear();
    free_spans.clear();
    heap.clear();
    span_left.assign((size_t)E, -1);
    due_with.assign((size_t)E, -1);
    wind_left.assign((size_t)E, 0);   // how many times the shape is wound round just left of each edge in the row
    span_right.assign((size_t)E, -1);
    in_reach.assign((size_t)E, -1);   // the step an edge was last within reach of
    going.assign((size_t)E, -1);      // the pass (height) an edge ends at, once it is reached
    int step = 0, pass = 0;
    due_y.assign((size_t)E, 0.0f);

    // Half a thousandth of a pixel, or two of the steps the furthest of the
    // numbers go in: a ring 30 000 px across has its points 0.002 apart out
    // there, and what is under a step is not a change of places.
    float reach = 0.0f;
    for (const Edge& e : es)
        reach = fmaxf(reach, fmaxf(fmaxf(fabsf(e.x0), fabsf(e.x1)), fmaxf(fabsf(e.y0), fabsf(e.y1))));
    const float kSliver = fmaxf(0.0005f, reach * 2.4e-7f);
    const float kFar    = 3.0e38f;
    auto x_at = [&](int i, float y) {
        const Edge& e = es[(size_t)i];
        return y <= e.y0 ? e.x0 : y >= e.y1 ? e.x1 : e.x0 + (e.x1 - e.x0) * ((y - e.y0) / (e.y1 - e.y0));
    };
    auto trapezoid = [&](Vec2 lt, Vec2 rt, Vec2 rb, Vec2 lb) {
        if (rt.x > lt.x)
        {
            out.push_back(lt);
            out.push_back(rt);
            out.push_back(rb);
        }
        if (rb.x > lb.x)
        {
            out.push_back(lt);
            out.push_back(rb);
            out.push_back(lb);
        }
    };
    auto close = [&](int si, float y) {
        Span& s = spans[(size_t)si];
        if (!s.live)
            return;
        if (y > s.y)
            trapezoid(Vec2(s.xl, s.y), Vec2(s.xr, s.y), Vec2(x_at(s.re, y), y), Vec2(x_at(s.le, y), y));
        if (span_left[(size_t)s.le] == si)
            span_left[(size_t)s.le] = -1;
        if (span_right[(size_t)s.re] == si)
            span_right[(size_t)s.re] = -1;
        s.live = false;
        free_spans.push_back(si);
    };
    auto give_up = [&]() {
        out.resize(out_was);
        return false;
    };
    // An edge's place in the row, or -1: the row is in order of x, so it is
    // near where its x at `y` falls -- beside it when two are about to change
    // places. Looked for from one end, a long row cost its length at every
    // crossing.
    auto place_of = [&](int e, float y) {
        const float x = x_at(e, y);
        int         a = 0, b = (int)row.size();
        while (a < b)
        {
            const int m = (a + b) / 2;
            if (x_at(row[(size_t)m], y) < x)
                a = m + 1;
            else
                b = m;
        }
        for (int d = 0; d < 32; ++d)
        {
            if (a + d < (int)row.size() && row[(size_t)(a + d)] == e)
                return a + d;
            if (a - d - 1 >= 0 && row[(size_t)(a - d - 1)] == e)
                return a - d - 1;
        }
        const auto it = std::find(row.begin(), row.end(), e);
        return it == row.end() ? -1 : (int)(it - row.begin());
    };

    // Crossings are found one at a time and each is a height of its own: no
    // more of them than pairs of edges, with room for one found twice.
    long long budget = 4LL * (long long)E * (long long)E + 4096;
    size_t    si = 0, ei = 0;
    while (ei < (size_t)E)
    {
        float y = es[(size_t)by_end[ei]].y1;
        if (si < (size_t)E && es[(size_t)by_start[si]].y0 < y)
            y = es[(size_t)by_start[si]].y0;
        if (!heap.empty() && heap.front().y < y)
            y = heap.front().y;

        // ---- what happens at y, and where along the row ---------------------
        // An edge ending, an edge starting, two neighbours changing places:
        // each is at one place in the row, and each place is seen to by
        // itself, with the edges either side of it. Heights are floats, and
        // with a million crossings a quarter of them fall on a height
        // something else happens at, somewhere else along the row: taken as
        // one stretch from the first to the last, every such step put
        // hundreds of edges in order again (review 2026-11-13f: 5 s for a
        // chart of 16 000 samples).
        gone.clear();
        come.clear();
        spots.clear();
        ++pass;
        for (; ei < (size_t)E && es[(size_t)by_end[ei]].y1 <= y; ++ei)
            gone.push_back(by_end[ei]);
        for (; si < (size_t)E && es[(size_t)by_start[si]].y0 <= y; ++si)
            come.push_back(by_start[si]);
        while (!heap.empty() && heap.front().y <= y)
        {
            const Cross c = heap.front();
            std::pop_heap(heap.begin(), heap.end());
            heap.pop_back();
            // Only while the two are still side by side. Parted since -- an
            // edge come between them, one of them gone -- there is nothing to
            // do: they are looked at again if they ever stand together again.
            const bool here = es[(size_t)c.a].y1 > y && es[(size_t)c.a].y0 < y && es[(size_t)c.b].y1 > y &&
                              es[(size_t)c.b].y0 < y;
            const int  pa = here ? place_of(c.a, y) : -1, pb = here ? place_of(c.b, y) : -1;
            if (pa >= 0 && pb >= 0 && (pa - pb == 1 || pb - pa == 1))
            {
                spots.push_back(Spot{ pa, -1, 0 });
                spots.push_back(Spot{ pb, -1, 0 });
            }
            else if (due_with[(size_t)c.a] == c.b)
                due_with[(size_t)c.a] = -1;   // may be asked for again
        }
        for (int e : gone)
        {
            const int at = place_of(e, y);
            if (at < 0)
                continue;   // never in the row
            going[(size_t)e] = pass;
            spots.push_back(Spot{ at, -1, -es[(size_t)e].w });
        }
        for (int e : come)
        {
            // Where it goes among the edges already there, by where each is at y.
            const float x = es[(size_t)e].x0;
            int         a = 0, b = (int)row.size();
            while (a < b)
            {
                const int m = (a + b) / 2;
                if (x_at(row[(size_t)m], y) < x)
                    a = m + 1;
                else
                    b = m;
            }
            spots.push_back(Spot{ a, e, es[(size_t)e].w });
        }
        if (spots.empty())
            continue;   // nothing of it is in the row any more
        std::sort(spots.begin(), spots.end(), [](const Spot& l, const Spot& r) { return l.at < r.at; });

        // The next height anything happens at: the order found below holds to there.
        float next = kFar;
        if (ei < (size_t)E)
            next = es[(size_t)by_end[ei]].y1;
        if (si < (size_t)E && es[(size_t)by_start[si]].y0 < next)
            next = es[(size_t)by_start[si]].y0;
        if (!heap.empty() && heap.front().y < next)
            next = heap.front().y;
        // Asked for once: every look at two neighbours that are going to
        // cross finds the same crossing again, at a height a rounding away.
        auto push = [&](float at, int a, int b) {
            if (due_with[(size_t)a] == b && due_y[(size_t)a] > y && due_y[(size_t)a] <= at)
                return;
            due_with[(size_t)a] = b;
            due_y[(size_t)a]    = at;
            heap.push_back(Cross{ at, a, b });
            std::push_heap(heap.begin(), heap.end());
            --budget;
        };

        // From the right, so that the places further left stay where the
        // spots say they are while edges go and come.
        size_t spot_end = spots.size();
        while (spot_end > 0)
        {
            // One stretch: a spot with a neighbour either side, and the spots
            // whose stretches meet it.
            size_t spot_from = spot_end - 1;
            int    lo = spots[spot_from].at - 1, hi = spots[spot_end - 1].at + 1;
            int    net = spots[spot_from].w;   // of the spots taken so far: not 0, and the stretch goes on left
            // The edges of the spots in [from, to) that end are taken out of
            // the row between `lo` and `end`, and those that start put in at
            // `lo`; what was bound by one that ended is noted. How many more
            // edges the stretch has for it.
            auto change = [&](size_t from, size_t to, int at_lo, int end) {
                int kept = at_lo;
                for (int i = at_lo; i < end; ++i)
                {
                    const int e = row[(size_t)i];
                    if (going[(size_t)e] != pass)
                    {
                        row[(size_t)kept++] = e;
                        continue;
                    }
                    in_reach[(size_t)e] = step;
                    if (span_left[(size_t)e] >= 0)
                        olds.push_back(span_left[(size_t)e]);
                    if (span_right[(size_t)e] >= 0)
                        olds.push_back(span_right[(size_t)e]);
                }
                int more = kept - end;
                row.erase(row.begin() + kept, row.begin() + end);
                for (size_t k = from; k < to; ++k)
                    if (spots[k].come >= 0)
                    {
                        row.insert(row.begin() + at_lo, spots[k].come);
                        ++more;
                    }
                return more;
            };
            // The spots further left whose stretches reach this one's left end
            // are part of it. With `changed_from` (not -1): their edges go and
            // come now, in what of the stretch is left of that place -- the
            // rest has had its own already.
            auto take_left = [&](int changed_from) {
                bool any = false;
                while (spot_from > 0 && (net != 0 || spots[spot_from - 1].at + 1 >= lo - 1))
                {
                    const size_t was_from = spot_from;
                    --spot_from;
                    net += spots[spot_from].w;
                    while (spot_from > 0 && spots[spot_from - 1].at == spots[spot_from].at)
                        net += spots[--spot_from].w;
                    int new_lo = spots[spot_from].at - 1;
                    new_lo     = new_lo < 0 ? 0 : new_lo;
                    lo         = new_lo < lo ? new_lo : lo;
                    if (changed_from >= 0)
                    {
                        hi += change(spot_from, was_from, lo, changed_from);
                        changed_from = lo;
                    }
                    any = true;
                }
                return any;
            };
            lo = lo < 0 ? 0 : lo;
            take_left(-1);
            hi = hi > (int)row.size() - 1 ? (int)row.size() - 1 : hi;
            // Edges that stand exactly where the outermost of these do go with
            // them: the order of edges through one point is theirs below it.
            for (bool more = true; more;)
            {
                more = false;
                while (lo > 0 && lo < (int)row.size() &&
                       x_at(row[(size_t)lo], y) - x_at(row[(size_t)lo - 1], y) <= 0.0f)
                {
                    --lo;
                    more = true;
                }
                more = take_left(-1) || more;
            }
            while (hi >= 0 && hi + 1 < (int)row.size() &&
                   x_at(row[(size_t)hi + 1], y) - x_at(row[(size_t)hi], y) <= 0.0f)
                ++hi;
            const size_t spot_to = spot_end;
            spot_end             = spot_from;   // whatever happens below, the next stretch is the one before

            olds.clear();
            ++step;
            hi += change(spot_from, spot_to, lo, hi + 1 < (int)row.size() ? hi + 1 : (int)row.size());
            if (row.empty())
            {
                for (int s : olds)
                    close(s, y);
                continue;
            }
            if (next >= kFar)
                return give_up();   // edges in the row and nothing to end them

            // ---- the order from here to the next height --------------------
            for (int tries = 0;; ++tries)
            {
                if (budget < 0 || tries > 8 * (int)row.size() + 256)
                    return give_up();
                const float probe = y + (next - y) * 0.5f;
                if (lo <= hi)
                {
                    keys.resize((size_t)(hi - lo + 1));
                    for (int i = lo; i <= hi; ++i)
                        keys[(size_t)(i - lo)] = x_at(row[(size_t)i], probe);
                    for (int i = lo + 1; i <= hi; ++i)   // nearly in order already
                    {
                        const float k = keys[(size_t)(i - lo)];
                        const int   e = row[(size_t)i];
                        int         j = i;
                        while (j > lo && keys[(size_t)(j - 1 - lo)] > k)
                        {
                            keys[(size_t)(j - lo)] = keys[(size_t)(j - 1 - lo)];
                            row[(size_t)j]         = row[(size_t)j - 1];
                            --j;
                        }
                        keys[(size_t)(j - lo)] = k;
                        row[(size_t)j]         = e;
                    }
                }
                bool again = false;
                for (int i = (lo > 0 ? lo - 1 : 0); i <= hi && i + 1 < (int)row.size(); ++i)
                {
                    const int   a = row[(size_t)i], b = row[(size_t)i + 1];
                    const float gp = x_at(b, probe) - x_at(a, probe);
                    if (gp < -kSliver)
                    {
                        // Only with an edge beyond the stretch: it is within it
                        // now -- and so is a spot not seen to yet that it
                        // reaches, its edges gone and come first.
                        if (i < lo)
                        {
                            const int was_lo = lo;
                            lo               = i;
                            take_left(was_lo);   // the places after it may have moved: `i` is not to be used again
                        }
                        else if (i + 1 > hi)
                            hi = i + 1;
                        again = true;
                        break;
                    }
                    const float gy = x_at(b, y) - x_at(a, y);
                    if (gy < -kSliver)
                    {
                        // The other way round at y: they change places before
                        // the probe, and that height is the next.
                        float at = y + (probe - y) * (gy / (gy - (gp > 0.0f ? gp : 0.0f)));
                        if (!(at > y))
                            at = nextafterf(y, kFar);
                        if (at < next)
                        {
                            push(at, a, b);
                            next  = heap.front().y < at ? heap.front().y : at;
                            again = true;
                            break;
                        }
                        continue;
                    }
                    const float ye = es[(size_t)a].y1 < es[(size_t)b].y1 ? es[(size_t)a].y1 : es[(size_t)b].y1;
                    if (ye > probe)
                    {
                        const float ge = x_at(b, ye) - x_at(a, ye);
                        if (ge < -kSliver)
                        {
                            const float g0 = gp > 0.0f ? gp : 0.0f;
                            float       at = probe + (ye - probe) * (g0 / (g0 - ge));
                            if (!(at > y))
                                at = nextafterf(y, kFar);
                            // Whenever it is due: these two are not looked at
                            // again until something happens beside them.
                            push(at, a, b);
                        }
                    }
                }
                if (!again)
                    break;
            }
            spot_end = spot_from;   // those it took on the way are seen to as well

            // ---- the spans across the reach -------------------------------------
            // What is left of the reach is as it was -- the count of windings there
            // is the one kept with the edge before it -- and so is what is right of
            // it. A span that reaches out of it on either side has its other edge
            // out there, which the span itself knows: nothing is looked at beyond
            // the reach, however far the fill goes on (a filled shape with a
            // thousand edges inside it was walked from side to side at each of
            // their crossings).
            const int before = lo > 0 ? wind_left[(size_t)row[(size_t)lo - 1]] + es[(size_t)row[(size_t)lo - 1]].w : 0;
            for (int i = lo; i <= hi; ++i)
            {
                const int e = row[(size_t)i];
                in_reach[(size_t)e] = step;
                if (span_left[(size_t)e] >= 0)
                    olds.push_back(span_left[(size_t)e]);
                if (span_right[(size_t)e] >= 0)
                    olds.push_back(span_right[(size_t)e]);
            }
            int le_out = -1, re_out = -1;   // the far edges of the spans that reach out of it
            for (int sp : olds)
            {
                Span& o = spans[(size_t)sp];
                o.keep  = false;
                if (!o.live)
                    continue;
                if (in_reach[(size_t)o.le] != step)
                    le_out = o.le;
                if (in_reach[(size_t)o.re] != step)
                    re_out = o.re;
            }
            // The spans as they are now: pairs of edges, -2 for "out of the reach".
            pairs.clear();
            int w = before, left = before > 0 ? -2 : -1;
            for (int i = lo; i <= hi; ++i)
            {
                const int e   = row[(size_t)i];
                const int was = w;
                wind_left[(size_t)e] = was;
                w += es[(size_t)e].w;
                if (was <= 0 && w > 0)
                    left = e;
                else if (was > 0 && w <= 0)
                {
                    pairs.push_back(left);
                    pairs.push_back(e);
                    left = -1;
                }
            }
            if (w > 0)
            {
                pairs.push_back(left);
                pairs.push_back(-2);
            }
            // Filled right across and nothing of it bounded here, before or now:
            // the span over the reach goes on as it is.
            if (olds.empty() && pairs.size() == 2 && pairs[0] == -2 && pairs[1] == -2)
                continue;
            // A span that covered the whole reach, and is cut into now: its edges
            // are the first one to the left with nothing filled before it, and
            // that span's other edge.
            if ((before > 0 && le_out < 0) || (w > 0 && re_out < 0))
            {
                if (before <= 0)
                    return give_up();   // nothing filled to its left, and no span of its own
                int i = lo - 1;
                while (i > 0 && wind_left[(size_t)row[(size_t)i]] > 0)
                    --i;
                const int over = i >= 0 ? span_left[(size_t)row[(size_t)i]] : -1;
                if (over < 0)
                    return give_up();   // filled, and no span says so
                spans[(size_t)over].keep = false;
                olds.push_back(over);
                if (le_out < 0)
                    le_out = spans[(size_t)over].le;
                if (re_out < 0)
                    re_out = spans[(size_t)over].re;
            }
            for (size_t k = 0; k + 1 < pairs.size(); k += 2)
            {
                if (pairs[k] == -2)
                    pairs[k] = le_out;
                if (pairs[k + 1] == -2)
                    pairs[k + 1] = re_out;
                if (pairs[k] < 0 || pairs[k + 1] < 0)
                    return give_up();
                // The same two edges as before: it goes on.
                const int was = span_left[(size_t)pairs[k]];
                if (was >= 0 && spans[(size_t)was].live && spans[(size_t)was].re == pairs[k + 1])
                {
                    spans[(size_t)was].keep = true;
                    pairs[k] = -1;
                }
            }
            for (int sp : olds)
                if (!spans[(size_t)sp].keep)
                    close(sp, y);
            for (size_t k = 0; k + 1 < pairs.size(); k += 2)
            {
                if (pairs[k] < 0)
                    continue;
                const int l = pairs[k], r = pairs[k + 1];
                int       n;
                if (free_spans.empty())
                {
                    n = (int)spans.size();
                    spans.push_back(Span{});
                }
                else
                {
                    n = free_spans.back();
                    free_spans.pop_back();
                }
                spans[(size_t)n]      = Span{ l, r, y, x_at(l, y), x_at(r, y), true, true };
                span_left[(size_t)l]  = n;
                span_right[(size_t)r] = n;
            }
        }
    }
    return true;
}

// The fill of closed rings, as scan_fill_bands() describes it: by the sweep,
// and by bands if the sweep gives up.
//
// Swept down the screen, or across it: the row the sweep keeps holds every
// edge the line it has reached crosses, and putting one in or taking one out
// moves the rest along. A shape much wider than it is tall, its edges going up
// and down -- a chart a screen high and thirty screens long -- has all of
// them in the row at every height, and the work went with the square of its
// points (54 000: a third of a second, review 2026-11-13g); swept from left to
// right there are two or three in the row at a time. So the way that meets
// fewer edges is taken: a level line meets, on average, the edges' heights
// added up over the shape's height, an upright one their widths over its
// width. Across is the same sweep with x and y changed over -- a shape turned
// over, so each ring is taken backwards to wind as it did.
void scan_fill(const std::vector<const std::vector<Vec2>*>& rings, std::vector<Vec2>& out)
{
    double sum_w = 0.0, sum_h = 0.0;
    Vec2   lo, hi;
    bool   any = false;
    for (const std::vector<Vec2>* r : rings)
    {
        const size_t n = r->size();
        if (n < 3)
            continue;
        for (size_t i = n - 1, j = 0; j < n; i = j++)
        {
            const Vec2 a = (*r)[i], b = (*r)[j];
            sum_w += fabs((double)b.x - (double)a.x);
            sum_h += fabs((double)b.y - (double)a.y);
            if (!any)
                lo = hi = a;
            any  = true;
            lo.x = a.x < lo.x ? a.x : lo.x;
            lo.y = a.y < lo.y ? a.y : lo.y;
            hi.x = a.x > hi.x ? a.x : hi.x;
            hi.y = a.y > hi.y ? a.y : hi.y;
        }
    }
    const double w = (double)hi.x - (double)lo.x, h = (double)hi.y - (double)lo.y;
    // Only where it is worth the copy: a row of some length, and at most half
    // as long the other way.
    const bool across = any && w > 0.0 && h > 0.0 && sum_h / h > 16.0 && sum_w / w * 2.0 < sum_h / h;
    if (!across)
    {
        if (!sweep_fill(rings, out))
            scan_fill_bands(rings, out);
        return;
    }
    static thread_local std::vector<std::vector<Vec2>>            turned;
    static thread_local std::vector<const std::vector<Vec2>*>     turned_rings;
    if (turned.size() < rings.size())
        turned.resize(rings.size());
    turned_rings.clear();
    for (size_t k = 0; k < rings.size(); ++k)
    {
        const std::vector<Vec2>& from = *rings[k];
        std::vector<Vec2>&       to   = turned[k];
        to.resize(from.size());
        for (size_t i = 0, n = from.size(); i < n; ++i)
            to[i] = Vec2(from[n - 1 - i].y, from[n - 1 - i].x);
        turned_rings.push_back(&to);
    }
    const size_t was = out.size();
    if (!sweep_fill(turned_rings, out))
        scan_fill_bands(turned_rings, out);
    // Back the way it lies, each triangle wound as the sweep winds them.
    for (size_t k = was; k + 2 < out.size(); k += 3)
    {
        const Vec2 a = out[k], b = out[k + 1], c = out[k + 2];
        out[k]     = Vec2(a.y, a.x);
        out[k + 1] = Vec2(c.y, c.x);
        out[k + 2] = Vec2(b.y, b.x);
    }
}

// Whether segment (h, o) properly crosses an edge of the closed ring `r`,
// leaving out the edges that meet at r[skip] (skip may be -1).
bool crosses_ring(Vec2 h, Vec2 o, const std::vector<Vec2>& r, size_t skip)
{
    for (size_t i = 0, j = r.size() - 1; i < r.size(); j = i++)
    {
        if (i == skip || j == skip)
            continue;
        const Vec2 a = r[j], b = r[i];
        const float d1 = tri_area2(h, o, a), d2 = tri_area2(h, o, b);
        const float d3 = tri_area2(a, b, h), d4 = tri_area2(a, b, o);
        if (((d1 > 0.0f) != (d2 > 0.0f)) && ((d3 > 0.0f) != (d4 > 0.0f)))
            return true;
    }
    return false;
}

// Cuts a hole into the ring around it: the hole's rightmost point is joined to
// a point on the outer ring that it can see, and the two become one contour
// traced through the bridge and back. The textbook construction. "Can see"
// is through nothing: not the outer ring, not the hole itself (the nearest
// outer point is on its far side when it sits off centre in a circle), and
// not a hole still to be bridged (`pending`).
void bridge_hole(std::vector<Vec2>& outer, const std::vector<Vec2>& hole,
                 const std::vector<const std::vector<Vec2>*>& pending)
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
        bool blocked = crosses_ring(h, o, outer, cand.second) || crosses_ring(h, o, hole, hi);
        for (size_t k = 0; k < pending.size() && !blocked; ++k)
            blocked = crosses_ring(h, o, *pending[k], (size_t)-1);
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

// Whether two edges of these closed rings cross where neither has a point --
// what the half-pixel inset does to rings nearer one another, or to one
// nearer itself, than a pixel or so (a pinch, a sliver, a thin spike's
// sides, whatever a sharp corner's miter reaches across).
//
// Asked of every fill, so it has to cost little where nothing crosses: the
// edges are filed into bands of y (about the square root of how many there
// are), and in each band sorted on their left ends and tried against those
// that start before they end. Sorted on x alone, every edge of a circle was
// tried against every edge above and below it -- a ring with a hole took
// twice as long to fill as before the check. A pair in several bands is
// tried in the first one they share.
bool rings_cross(const std::vector<const std::vector<Vec2>*>& rings)
{
    struct Seg
    {
        Vec2  a, b;
        float lo, hi;     // in x
        int   first;      // the first band it is in
    };
    static thread_local std::vector<Seg> segs;
    static thread_local std::vector<int> start, fill, order;
    segs.clear();
    float y_lo = 1e30f, y_hi = -1e30f;
    for (const std::vector<Vec2>* r : rings)
    {
        const size_t n = r->size();
        if (n < 3)
            continue;
        for (size_t i = n - 1, j = 0; j < n; i = j++)
        {
            const Vec2 a = (*r)[i], b = (*r)[j];
            segs.push_back({ a, b, a.x < b.x ? a.x : b.x, a.x < b.x ? b.x : a.x, 0 });
            y_lo = fminf(y_lo, fminf(a.y, b.y));
            y_hi = fmaxf(y_hi, fmaxf(a.y, b.y));
        }
    }
    if (segs.size() < 4)
        return false;

    int bands = (int)sqrtf((float)segs.size());
    bands     = bands < 1 ? 1 : bands > 256 ? 256 : bands;
    const float step = (y_hi - y_lo) / (float)bands;
    if (!(step > 0.0f))
        bands = 1;
    const auto band_of = [&](float y) {
        if (bands == 1)
            return 0;
        const int k = (int)((y - y_lo) / step);
        return k < 0 ? 0 : k >= bands ? bands - 1 : k;
    };
    start.assign((size_t)bands + 1, 0);
    for (Seg& sg : segs)
    {
        const int k0 = band_of(fminf(sg.a.y, sg.b.y)), k1 = band_of(fmaxf(sg.a.y, sg.b.y));
        sg.first = k0;
        for (int k = k0; k <= k1; ++k)
            ++start[(size_t)k + 1];
    }
    for (int k = 0; k < bands; ++k)
        start[(size_t)k + 1] += start[(size_t)k];
    order.resize((size_t)start[(size_t)bands]);
    fill.assign(start.begin(), start.end() - 1);
    for (size_t i = 0; i < segs.size(); ++i)
    {
        const Seg& sg = segs[i];
        const int  k1 = band_of(fmaxf(sg.a.y, sg.b.y));
        for (int k = sg.first; k <= k1; ++k)
            order[(size_t)fill[(size_t)k]++] = (int)i;
    }

    const auto side = [](Vec2 a, Vec2 b, Vec2 q) {
        return (double)(b.x - a.x) * (double)(q.y - a.y) - (double)(q.x - a.x) * (double)(b.y - a.y);
    };
    for (int k = 0; k < bands; ++k)
    {
        int* const lo = order.data() + start[(size_t)k];
        int* const hi = order.data() + start[(size_t)k + 1];
        std::sort(lo, hi, [&](int x, int y) { return segs[(size_t)x].lo < segs[(size_t)y].lo; });
        for (int* i = lo; i < hi; ++i)
        {
            const Seg&  sg   = segs[(size_t)*i];
            const float s_lo = sg.a.y < sg.b.y ? sg.a.y : sg.b.y, s_hi = sg.a.y < sg.b.y ? sg.b.y : sg.a.y;
            for (int* j = i + 1; j < hi && segs[(size_t)*j].lo < sg.hi; ++j)
            {
                const Seg& t = segs[(size_t)*j];
                if ((sg.first > t.first ? sg.first : t.first) != k)
                    continue;   // met in an earlier band
                if ((t.a.y < s_lo && t.b.y < s_lo) || (t.a.y > s_hi && t.b.y > s_hi))
                    continue;
                const double d0 = side(sg.a, sg.b, t.a), d1 = side(sg.a, sg.b, t.b);
                if (!((d0 > 0.0 && d1 < 0.0) || (d0 < 0.0 && d1 > 0.0)))
                    continue;
                const double d2 = side(t.a, t.b, sg.a), d3 = side(t.a, t.b, sg.b);
                if ((d2 > 0.0 && d3 < 0.0) || (d2 < 0.0 && d3 > 0.0))
                    return true;
            }
        }
    }
    return false;
}

// Whether a stroke of `p`, `width` wide, may cover a pixel more than once: a
// line that crosses itself or another contour of the path (a grid drawn as
// one path), comes back beside itself nearer than its width, or turns more
// tightly than half its width. stroke_path() draws a quad for every segment,
// so such a stroke in a see-through colour is darker where it lies on itself
// -- and a Canvas's stroke is one shape, painted once (the fill covers the
// stroked outline; so does the HTML canvas).
//
// A cheap, cautious answer: each contour's two sides are stood half a width
// off the line, mitered at the corners and squared off half a width past
// the ends (what a cap reaches), and the rings they make are asked whether
// any two edges cross. A corner's outer miter reaches further than a round
// or bevel join does, so yes may be said of a stroke that only comes near
// itself at one; never no of one that overlaps -- but for a contour lying
// wholly inside another's line without touching its sides, which is asked
// for apart, and for one drawn exactly on top of another.
bool stroke_overlaps(const Path& p, float width)
{
    const float hw = width * 0.5f;
    if (!(hw > 0.0f) || p.empty())
        return false;

    struct Sides
    {
        std::vector<Vec2> a, b;   // closed: the two rails; open: `a` is the one ring
        bool              closed = false;
        Vec2              on;     // a point of the line itself
        Vec2              lo, hi; // the box its rings are in
    };
    std::vector<Sides> all;
    std::vector<Vec2>  line;
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const Vec2* src    = p.contour(ci);
        const int   count  = p.contour_size(ci);
        bool        closed = p.contour_closed(ci);
        line.clear();
        for (int i = 0; i < count; ++i)
            if (line.empty() || fabsf(src[i].x - line.back().x) > kSamePoint ||
                fabsf(src[i].y - line.back().y) > kSamePoint)
                line.push_back(src[i]);
        if (closed && line.size() > 2 && fabsf(line.front().x - line.back().x) <= kSamePoint &&
            fabsf(line.front().y - line.back().y) <= kSamePoint)
            line.pop_back();
        const int n = (int)line.size();
        if (n == 0)
            continue;
        Sides s;
        s.on = line[0];
        if (n == 1)
        {
            // A dot: the square its cap fits in.
            const Vec2 c = line[0];
            s.a = { Vec2(c.x - hw, c.y - hw), Vec2(c.x + hw, c.y - hw), Vec2(c.x + hw, c.y + hw),
                    Vec2(c.x - hw, c.y + hw) };
            all.push_back(std::move(s));
            continue;
        }
        if (n == 2)
            closed = false;
        std::vector<Vec2> lft, rgt;
        lft.reserve((size_t)n);
        rgt.reserve((size_t)n);
        for (int i = 0; i < n; ++i)
        {
            const bool has_prev = closed || i > 0, has_next = closed || i + 1 < n;
            const Vec2 here = line[(size_t)i];
            Vec2  d0, d1;
            float l0 = 1e30f, l1 = 1e30f;
            if (has_prev)
            {
                const Vec2 q = line[(size_t)((i + n - 1) % n)];
                d0 = Vec2(here.x - q.x, here.y - q.y);
                l0 = sqrtf(d0.x * d0.x + d0.y * d0.y);
                d0 = unit(d0);
            }
            if (has_next)
            {
                const Vec2 q = line[(size_t)((i + 1) % n)];
                d1 = Vec2(q.x - here.x, q.y - here.y);
                l1 = sqrtf(d1.x * d1.x + d1.y * d1.y);
                d1 = unit(d1);
            }
            if (!has_prev)
                d0 = d1;
            if (!has_next)
                d1 = d0;
            const float dot = d0.x * d1.x + d0.y * d1.y;
            // Doubling back, or all but: the two legs lie on one another.
            if (dot < -0.94f)
                return true;
            // A corner whose inner side reaches further back along a leg
            // than half that leg is long: the legs' insides lie on one
            // another there. It is what a curve turning tighter than half
            // the width comes to, flattened -- whose inner rail turns inside
            // out without an edge of it crossing another.
            if (has_prev && has_next && dot < 0.9999f &&
                hw * sqrtf((1.0f - dot) / (1.0f + dot)) > 0.5f * fminf(l0, l1))
                return true;
            const Vec2  nrm = unit(Vec2(-(d0.y + d1.y), d0.x + d1.x));
            const float k   = hw / sqrtf((1.0f + dot) * 0.5f);
            Vec2        at  = here;
            if (!has_prev)
                at = Vec2(at.x - d1.x * hw, at.y - d1.y * hw);
            if (!has_next)
                at = Vec2(at.x + d0.x * hw, at.y + d0.y * hw);
            lft.push_back(Vec2(at.x + nrm.x * k, at.y + nrm.y * k));
            rgt.push_back(Vec2(at.x - nrm.x * k, at.y - nrm.y * k));
        }
        s.closed = closed;
        if (closed)
        {
            s.a.swap(lft);
            s.b.swap(rgt);
        }
        else
        {
            s.a.swap(lft);
            s.a.insert(s.a.end(), rgt.rbegin(), rgt.rend());
        }
        all.push_back(std::move(s));
    }
    if (all.empty())
        return false;

    std::vector<const std::vector<Vec2>*> rings;
    for (const Sides& s : all)
    {
        rings.push_back(&s.a);
        if (s.closed)
            rings.push_back(&s.b);
    }
    if (rings_cross(rings))
        return true;

    // No edges cross: two contours overlap only if one lies inside the
    // other's line, or their sides run along one another (two lines side by
    // side, nearer than they are wide: the ends of their boxes lie on one
    // line and cross nothing). Odd crossings of a ray from a point of one
    // with the other's ring -- or with both rails of a closed one, between
    // which its line is: a point of the line itself, and the middles of up
    // to sixteen of its sides' edges.
    if (all.size() < 2)
        return false;
    const auto crossings = [](const std::vector<Vec2>& r, Vec2 q) {
        int          c = 0;
        const size_t n = r.size();
        for (size_t i = n - 1, j = 0; j < n; i = j++)
        {
            const Vec2 a = r[i], b = r[j];
            if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (q.y - a.y) / (b.y - a.y) * (b.x - a.x))
                ++c;
        }
        return c;
    };
    // Only pairs whose boxes meet are asked: a path of hundreds of lines
    // apart from one another (a hatching) is all pairs that are not.
    for (Sides& sd : all)
    {
        sd.lo = Vec2(1e30f, 1e30f);
        sd.hi = Vec2(-1e30f, -1e30f);
        for (const std::vector<Vec2>* r : { &sd.a, &sd.b })
            for (const Vec2& q : *r)
            {
                sd.lo = Vec2(fminf(sd.lo.x, q.x), fminf(sd.lo.y, q.y));
                sd.hi = Vec2(fmaxf(sd.hi.x, q.x), fmaxf(sd.hi.y, q.y));
            }
    }
    for (size_t i = 0; i < all.size(); ++i)
        for (size_t j = 0; j < all.size(); ++j)
        {
            if (i == j || all[i].lo.x > all[j].hi.x || all[j].lo.x > all[i].hi.x ||
                all[i].lo.y > all[j].hi.y || all[j].lo.y > all[i].hi.y)
                continue;
            const auto inside = [&](Vec2 q) {
                int c = crossings(all[j].a, q);
                if (all[j].closed)
                    c += crossings(all[j].b, q);
                return (c & 1) != 0;
            };
            if (inside(all[i].on))
                return true;
            for (const std::vector<Vec2>* r : { &all[i].a, &all[i].b })
            {
                const size_t n    = r->size();
                const size_t step = n > 16 ? n / 16 : 1;
                for (size_t k = 0; k < n; k += step)
                {
                    const Vec2 a = (*r)[k], b = (*r)[(k + 1) % n];
                    if (inside(Vec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f)))
                        return true;
                }
            }
        }
    return false;
}

void fill_path(DrawList& dl, const Path& p, uint32_t col, FillRule rule)
{
    if (invisible(col) || p.empty())
        return;

#ifdef DIL_SOFT
    // The software renderer fills an outline as it is, by its fill rule
    // (DrawList::add_path_fill()): nothing below, which cuts it into the
    // triangles a GPU wants, is reached in such a build.
    {
        static thread_local std::vector<Vec2> pts;
        static thread_local std::vector<int>  sizes;
        pts.clear();
        sizes.clear();
        for (int ci = 0; ci < p.contour_count(); ++ci)
        {
            const int n = p.contour_size(ci);
            if (n < 3)
                continue;
            pts.insert(pts.end(), p.contour(ci), p.contour(ci) + n);
            sizes.push_back(n);
        }
        dl.add_path_fill(pts.data(), sizes.data(), (int)sizes.size(), col, rule == FillRule::OddEven);
        return;
    }
#endif

    // ---- the contours ------------------------------------------------------
    // Scratch kept across calls, as ear_clip's is: an animated Shape runs
    // this every frame.
    static thread_local std::vector<Ring> rings;
    // ...the rings' own points too: clearing the list freed each ring's
    // vector, and every fill of every frame allocated them again (and the
    // offset rings below theirs, grown a push at a time) -- a third of what
    // an animated outline of a hundred points cost (review 2026-11-15).
    static thread_local std::vector<std::vector<Vec2>> spare;
    for (Ring& old : rings)
        if (old.pts.capacity() && old.pts.capacity() <= 4096 && spare.size() < 64)
            spare.push_back(std::move(old.pts));
    rings.clear();
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const int n = p.contour_size(ci);
        if (n < 3)
            continue;
        Ring r;
        if (!spare.empty())
        {
            r.pts = std::move(spare.back());
            spare.pop_back();
        }
        r.pts.assign(p.contour(ci), p.contour(ci) + n);
        // A contour written with its last point on top of its first has a
        // segment of no length in it, which the tessellator would trip on.
        if (r.pts.size() > 3 &&
            fabsf(r.pts.front().x - r.pts.back().x) < kSamePoint &&
            fabsf(r.pts.front().y - r.pts.back().y) < kSamePoint)
            r.pts.pop_back();
        // Out and back along one line -- a point whose neighbours are one
        // place -- encloses nothing, and an ear was cut across it: the point
        // goes, and one of the two it lay between.
        for (size_t k = 0; r.pts.size() > 3 && k < r.pts.size();)
        {
            const size_t m    = r.pts.size();
            const Vec2   prev = r.pts[(k + m - 1) % m], next = r.pts[(k + 1) % m];
            if (fabsf(prev.x - next.x) < kSamePoint && fabsf(prev.y - next.y) < kSamePoint)
            {
                const size_t first = k + 1 < m ? k : 0;   // k and the one after it, wrapping
                r.pts.erase(r.pts.begin() + (std::ptrdiff_t)(k + 1 < m ? k + 1 : k));
                r.pts.erase(r.pts.begin() + (std::ptrdiff_t)first);
                k = k > 1 ? k - 2 : 0;   // what is now round it may be the same again
                continue;
            }
            ++k;
        }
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
    //
    // Each ring is asked which others it is inside. Every ring asked of every
    // other was the square of their number: the thousands of pieces a long
    // chart crossing its base line is cut into took longer here than to fill
    // (and a hole asked every outline's every point whether it was inside:
    // a page of text as one path). So the rings are filed in bands along the
    // shape's longer side, by the stretch each one's box covers, and a point
    // asks the band it is in (review 2026-11-13g).
    static thread_local std::vector<int> band_start, band_rings;
    const int   ring_count = (int)rings.size();
    const bool  banded     = ring_count > 48;
    bool        band_on_y  = false;
    float       band_lo = 0.0f, band_step = 1.0f;
    int         band_count = 1;
    const auto  band_of = [&](float at) {
        const float f = (at - band_lo) / band_step;
        return !(f > 0.0f) ? 0 : f >= (float)band_count ? band_count - 1 : (int)f;
    };
    if (banded)
    {
        Vec2 lo = rings[0].lo, hi = rings[0].hi;
        for (const Ring& r : rings)
        {
            lo.x = r.lo.x < lo.x ? r.lo.x : lo.x;
            lo.y = r.lo.y < lo.y ? r.lo.y : lo.y;
            hi.x = r.hi.x > hi.x ? r.hi.x : hi.x;
            hi.y = r.hi.y > hi.y ? r.hi.y : hi.y;
        }
        band_on_y  = hi.y - lo.y > hi.x - lo.x;
        band_lo    = band_on_y ? lo.y : lo.x;
        band_count = (int)sqrtf((float)ring_count) * 2;
        band_count = band_count > 2048 ? 2048 : band_count;
        band_step  = ((band_on_y ? hi.y : hi.x) - band_lo) / (float)band_count;
        if (!(band_step > 0.0f))
        {
            band_step  = 1.0f;
            band_count = 1;
        }
        band_start.assign((size_t)band_count + 1, 0);
        for (const Ring& r : rings)
            for (int k = band_of(band_on_y ? r.lo.y : r.lo.x), k1 = band_of(band_on_y ? r.hi.y : r.hi.x); k <= k1; ++k)
                ++band_start[(size_t)k + 1];
        for (int k = 0; k < band_count; ++k)
            band_start[(size_t)k + 1] += band_start[(size_t)k];
        band_rings.resize((size_t)band_start[(size_t)band_count]);
        static thread_local std::vector<int> band_fill;
        band_fill.assign(band_start.begin(), band_start.end() - 1);
        for (int i = 0; i < ring_count; ++i)
        {
            const Ring& r = rings[(size_t)i];
            for (int k = band_of(band_on_y ? r.lo.y : r.lo.x), k1 = band_of(band_on_y ? r.hi.y : r.hi.x); k <= k1; ++k)
                band_rings[(size_t)band_fill[(size_t)k]++] = i;
        }
    }
    // `fn(j)` for every ring whose box holds `q`, in the order they were written.
    const auto holding = [&](Vec2 q, const auto& fn) {
        const auto ask = [&](int j) {
            const Ring& r = rings[(size_t)j];
            if (q.x >= r.lo.x && q.x <= r.hi.x && q.y >= r.lo.y && q.y <= r.hi.y)
                fn(j);
        };
        if (!banded)
        {
            for (int j = 0; j < ring_count; ++j)
                ask(j);
            return;
        }
        const int k = band_of(band_on_y ? q.y : q.x);
        for (int at = band_start[(size_t)k], end = band_start[(size_t)k + 1]; at < end; ++at)
            ask(band_rings[(size_t)at]);
    };
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        // A point that is certainly on the ring rather than beside it: the
        // midpoint of an edge is inside every other ring this one is inside.
        const Vec2 a = rings[(size_t)i].pts[0];
        const Vec2 b = rings[(size_t)i].pts[1];
        const Vec2 q((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);

        // How many contours the point is inside, and the sum of their
        // windings: the two numbers the two fill rules are defined on.
        int count = 0, winding = 0;
        holding(q, [&](int j) {
            if (j == i || !inside(rings[(size_t)j].pts, q))
                return;
            ++count;
            winding += rings[(size_t)j].area > 0.0f ? 1 : -1;
        });

        // Whether the shape is filled just outside the ring and just inside
        // it, where its own winding is added. A ring with the fill starting
        // inside it is an outline; with the fill ending there, a hole; and
        // with the same on both sides -- one wound the same way inside
        // another under the non-zero rule -- no edge at all, which is skipped
        // rather than filled a second time over the ring around it.
        bool filled_out, filled_in;
        if (rule == FillRule::OddEven)
        {
            filled_out = (count % 2) != 0;
            filled_in  = !filled_out;
        }
        else
        {
            filled_out = winding != 0;
            filled_in  = winding + (rings[(size_t)i].area > 0.0f ? 1 : -1) != 0;
        }
        rings[(size_t)i].skip = filled_out == filled_in;
        rings[(size_t)i].hole = filled_out && !filled_in;
    }
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        if (rings[(size_t)i].hole)
        {
            const Vec2 a = rings[(size_t)i].pts[0];
            const Vec2 b = rings[(size_t)i].pts[1];
            const Vec2 q((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);

            // The smallest outline containing it is the one it is a hole in
            // (of two as small, the one written first).
            float best = 0.0f;
            holding(q, [&](int j) {
                if (j == i || rings[(size_t)j].hole || rings[(size_t)j].skip)
                    return;
                const float a2   = fabsf(rings[(size_t)j].area);
                const int   into = rings[(size_t)i].into;
                if (into >= 0 && (a2 > best || (a2 == best && j > into)))
                    return;
                if (!inside(rings[(size_t)j].pts, q))
                    return;
                rings[(size_t)i].into = j;
                best                  = a2;
            });
        }
    }
    // A hole with nothing around it is not a hole after all -- a path whose one
    // contour is wound the "wrong" way is still a shape.
    for (Ring& r : rings)
        if (r.hole && r.into < 0)
            r.hole = false;

    const Vec2     uv   = draw_shared().white_uv;
    const uint32_t colt = col_clear(col);
    const float    aa   = dl.fringe_px() * 0.5f;

    // The two offset copies of one contour: `in` half a pixel towards the
    // filled side, `out` half a pixel away from it. The opaque part is cut from
    // the first, the fringe is the strip between them, and the true outline
    // runs down the middle.
    //
    // `in` and `out` go round together, a point of one for each point of the
    // other (the fringe is a strip between them); `from` says which point of
    // the contour each pair stands at. A sharp corner has two pairs (below).
    // `core` is `in` with no point said twice: the ring the opaque part is
    // cut from.
    struct Offset
    {
        std::vector<Vec2> in, out, core;
        std::vector<int>  from;

        void pair(Vec2 i, Vec2 o, int at)
        {
            in.push_back(i);
            out.push_back(o);
            from.push_back(at);
        }
        void set_core()
        {
            core.clear();
            for (const Vec2& v : in)
                if (core.empty() || core.back().x != v.x || core.back().y != v.y)
                    core.push_back(v);
            while (core.size() > 1 && core.front().x == core.back().x && core.front().y == core.back().y)
                core.pop_back();
        }
    };

    static thread_local std::vector<Offset> offs;
    static thread_local std::vector<Vec2>   edges;
    // A corner counts as sharp when its miter would stand more than twice the
    // fringe from it: the squared length of the two edges' averaged normal,
    // which is cos^2 of half the turn (under 0.25: an angle of under 60
    // degrees at the corner).
    constexpr float kSharpCorner = 0.25f;
    // Not cleared first: offset_rings() empties each one it fills, and the
    // vectors keep their room from one fill to the next.
    offs.resize((size_t)rings.size());

    // Wound so that `left_of` gives the normal pointing away from the filled
    // region: the outer contour the way area2 reports positive, every hole the
    // other way. That is also what makes a bridged contour a polygon rather
    // than a figure of eight.
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        std::vector<Vec2>& q = rings[(size_t)i].pts;
        const float        a = area2(q.data(), (int)q.size());
        if ((a < 0.0f) != rings[(size_t)i].hole)
            std::reverse(q.begin(), q.end());
    }

    // `sharp`: with the sharp corners cut as described below. Without, every
    // corner mitered on both sides: what rings that fold go back to.
    const auto offset_rings = [&](bool sharp) {
        for (int i = 0; i < (int)rings.size(); ++i)
        {
            const std::vector<Vec2>& q = rings[(size_t)i].pts;
            const int n = (int)q.size();
            edges.resize((size_t)n);
            for (int a0 = n - 1, b = 0; b < n; a0 = b++)
                edges[(size_t)a0] = unit(left_of(Vec2(q[(size_t)b].x - q[(size_t)a0].x,
                                                      q[(size_t)b].y - q[(size_t)a0].y)));

            Offset& o = offs[(size_t)i];
            o.in.clear();
            o.out.clear();
            o.from.clear();
            for (int a0 = n - 1, b = 0; b < n; a0 = b++)
            {
                const Vec2& n0 = edges[(size_t)a0];
                const Vec2& n1 = edges[(size_t)b];
                const Vec2& at = q[(size_t)b];
                const Vec2  avg((n0.x + n1.x) * 0.5f, (n0.y + n1.y) * 0.5f);
                const float d2 = avg.x * avg.x + avg.y * avg.y;

                // A sharp corner. Mitered on both sides, as a blunt one is, the
                // two rings' points run away along the bisector -- capped at ten
                // times the fringe, which is neither where the edges' offsets
                // meet nor near the corner: the strip between them lies along the
                // edges instead of across them, so the fringe was missing for the
                // length of a thin tip and the opaque part reached into where the
                // shape is a fraction of a pixel wide (a needle's point, a thin
                // slice of a pie: a row of dots), and a notch's tip was blurred
                // that far behind it. So the ring on the outer side of the turn
                // is cut square, a point off each edge, and the one on the inner
                // side stands where the two edges' offsets really meet -- where
                // the shape (or the notch) is a pixel wide. Between them the
                // fringe then rises with the width, which is the coverage.
                // That is, where the meeting point is beside both edges: past
                // the end of the shorter one the offsets do not meet there at
                // all (a sliver thin all the way, a nick two pixels deep), and
                // such a corner is mitered like a blunt one, as it always was.
                const Vec2& prev  = q[(size_t)a0];
                const Vec2& next  = q[(size_t)((b + 1) % n)];
                const float len0  = len(Vec2(at.x - prev.x, at.y - prev.y));
                const float len1  = len(Vec2(next.x - at.x, next.y - at.y));
                const float room  = len0 < len1 ? len0 : len1;
                // How far from the corner along an edge the meeting point is.
                const float along = d2 > 1.0e-7f ? aa * sqrtf((1.0f - d2) / d2) : 1.0e30f;
                if (sharp && d2 < kSharpCorner && along <= room)
                {
                    const float inv = 1.0f / d2;
                    const Vec2  far(avg.x * inv * aa, avg.y * inv * aa);
                    const bool  convex = (next.x - at.x) * n0.x + (next.y - at.y) * n0.y < 0.0f;
                    if (convex)
                    {
                        const Vec2 tip(at.x - far.x, at.y - far.y);
                        o.pair(tip, Vec2(at.x + n0.x * aa, at.y + n0.y * aa), b);
                        o.pair(tip, Vec2(at.x + n1.x * aa, at.y + n1.y * aa), b);
                    }
                    else
                    {
                        const Vec2 tip(at.x + far.x, at.y + far.y);
                        o.pair(Vec2(at.x - n0.x * aa, at.y - n0.y * aa), tip, b);
                        o.pair(Vec2(at.x - n1.x * aa, at.y - n1.y * aa), tip, b);
                    }
                    continue;
                }

                const Vec2 m = corner_normal(n0, n1);
                // The tip of a notch thin all the way (the offsets of its two
                // sides meet past the end of the shorter one, so it is not cut
                // as above): mitered, the opaque ring stood up to five pixels
                // beyond the tip, inside the shape, and what lay between was
                // left to the fringe -- a soft dent in solid fill, running on
                // from every hairline slit (review 2026-11-13g). The opaque ring
                // is cut square at the tip, as above; the clear one stays where
                // the miter puts it, back inside the notch.
                if (sharp && d2 < kSharpCorner && (next.x - at.x) * n0.x + (next.y - at.y) * n0.y > 0.0f)
                {
                    const Vec2 out(at.x + m.x * aa, at.y + m.y * aa);
                    o.pair(Vec2(at.x - n0.x * aa, at.y - n0.y * aa), out, b);
                    o.pair(Vec2(at.x - n1.x * aa, at.y - n1.y * aa), out, b);
                    continue;
                }
                o.pair(Vec2(at.x - m.x * aa, at.y - m.y * aa), Vec2(at.x + m.x * aa, at.y + m.y * aa), b);
            }
            o.set_core();
        }
    };
    offset_rings(true);

    static thread_local std::vector<Vec2> poly;
    static thread_local std::vector<int>  tris;
    static thread_local std::vector<Vec2>                     scanned;
    static thread_local std::vector<const std::vector<Vec2>*> scan_rings;
    const auto draw_scanned = [&]() {
        if (scanned.empty())
            return;
        const DrawIdx base = dl.vtx_index();
        dl.prim_reserve(scanned.size(), scanned.size());
        for (size_t k = 0; k < scanned.size(); ++k)
        {
            dl.prim_vtx(scanned[k], uv, col);
            dl.prim_idx(base + (DrawIdx)k);
        }
    };

    dl.prim_begin();

    // The inset rings reaching across one another, or one across itself:
    // ears cut from such a ring are anywhere (a six-point shape pinched to
    // half a pixel painted a hundred pixels beside itself), and a band of
    // them fills what one ring's fold winds round outside the shape. Then the
    // opaque part is cut from rings whose corners go in no further than half
    // a pixel -- a miter's reach in is what took a corner across the shape --
    // by bands, so whatever still folds is under a pixel of it.
    scan_rings.clear();
    for (int i = 0; i < (int)rings.size(); ++i)
        if (!rings[(size_t)i].skip)
            scan_rings.push_back(&offs[(size_t)i].core);
    // Found once for a path that stays as it is (Path::fold_known()): the
    // points, the fringe and the rule make the answer, and looking for
    // crossings is a third as much work again as filling a circle.
    uint64_t key = 0x9E3779B97F4A7C15ull ^ (uint64_t)(rule == FillRule::OddEven ? 1 : 2);
    {
        const auto mix = [&](uint32_t v) { key = (key ^ v) * 0x100000001B3ull; key ^= key >> 29; };
        uint32_t bits;
        memcpy(&bits, &aa, sizeof(bits));
        mix(bits);
        for (int ci = 0; ci < p.contour_count(); ++ci)
        {
            const Vec2* pts = p.contour(ci);
            const int   n   = p.contour_size(ci);
            mix((uint32_t)n);
            for (int k = 0; k < n; ++k)
            {
                memcpy(&bits, &pts[k].x, sizeof(bits));
                mix(bits);
                memcpy(&bits, &pts[k].y, sizeof(bits));
                mix(bits);
            }
        }
    }
    // One ring seen whole from its middle crosses nothing, itself included,
    // and is still wound as it was: nothing to look for, and no ears to cut
    // (below) -- what an outline redrawn every frame, a LoadingIndicator's,
    // spent three quarters of its fill on (review 2026-11-15).
    Vec2       middle;
    const bool fanned = rings.size() == 1 && !rings[0].skip && !p.touching() &&
                        seen_from_middle(offs[0].core, middle);
    bool folded = false;
    if (!fanned && !p.fold_known(key, folded))
    {
        folded = rings_cross(scan_rings);
        // ...or a ring turned inside out without crossing anything: all of
        // it thinner than a pixel -- a sliver with a spike on it -- its inset
        // points pass one another and the ring that comes out is wound the
        // other way, as large as the points happen to stand apart (two
        // triangles a hundred pixels across for a shape with no room in it
        // at all). By bands such a ring winds the wrong way round and paints
        // nothing, which is right.
        for (int i = 0; i < (int)rings.size() && !folded; ++i)
            if (!rings[(size_t)i].skip)
            {
                const std::vector<Vec2>& q  = rings[(size_t)i].pts;
                const std::vector<Vec2>& in = offs[(size_t)i].core;
                folded = in.size() < 3 ||
                         (area2(q.data(), (int)q.size()) > 0.0f) != (area2(in.data(), (int)in.size()) > 0.0f);
            }
        p.set_fold(key, folded);
    }
    // Folded, the sharp corners are mitered like the rest again: where a
    // shape is under a pixel wide there is no saying that the place a sharp
    // corner's far point stands at is inside it (or inside the notch) at all.
    if (folded)
        offset_rings(false);
    if (folded)
        for (int i = 0; i < (int)rings.size(); ++i)
        {
            const std::vector<Vec2>& q = rings[(size_t)i].pts;
            Offset&                  o = offs[(size_t)i];
            for (size_t k = 0; k < o.in.size(); ++k)
            {
                const Vec2& at = q[(size_t)o.from[k]];
                Vec2        d(at.x - o.in[k].x, at.y - o.in[k].y);
                const float l = len(d);
                if (l > aa)
                    o.in[k] = Vec2(at.x - d.x * (aa / l), at.y - d.y * (aa / l));
            }
            o.set_core();
        }

    // Contours that touch (split_crossings): all of them at once, by bands.
    const bool by_bands = p.touching() || folded;
    if (by_bands)
    {
        scan_rings.clear();
        for (int i = 0; i < (int)rings.size(); ++i)
            if (!rings[(size_t)i].skip)
                scan_rings.push_back(&offs[(size_t)i].core);
        scanned.clear();
        scan_fill(scan_rings, scanned);
        draw_scanned();
    }

    // ---- the interiors -----------------------------------------------------
    //
    // Cut from the offset contours rather than from the true ones, so that a
    // hole bridged into the ring around it does not have its two coincident
    // bridge edges pulled apart into a slit a pixel wide.
    // Each outline's holes, in the order they were written: the first, and
    // from each the next (every outline looked through all the rings for
    // them: the square of their number again, for a path of many marks).
    static thread_local std::vector<int> first_hole, next_hole;
    first_hole.assign(rings.size(), -1);
    next_hole.assign(rings.size(), -1);
    for (int j = (int)rings.size() - 1; j >= 0 && !by_bands; --j)
        if (rings[(size_t)j].hole && rings[(size_t)j].into >= 0)
        {
            next_hole[(size_t)j]                         = first_hole[(size_t)rings[(size_t)j].into];
            first_hole[(size_t)rings[(size_t)j].into] = j;
        }
    for (int i = 0; i < (int)rings.size() && !by_bands; ++i)
    {
        if (rings[(size_t)i].hole || rings[(size_t)i].skip)
            continue;

        poly = offs[(size_t)i].core;

        // Its holes, each bridged clear of the ones still to come.
        static thread_local std::vector<const std::vector<Vec2>*> pending;
        pending.clear();
        for (int j = first_hole[(size_t)i]; j >= 0; j = next_hole[(size_t)j])
            pending.push_back(&offs[(size_t)j].core);
        while (!pending.empty())
        {
            const std::vector<Vec2>* hole = pending.front();
            pending.erase(pending.begin());
            bridge_hole(poly, *hole, pending);
        }

        const int np = (int)poly.size();
        if (np < 3)
            continue;

        // A ring with no hole in it that is seen from its middle: a fan.
        Vec2 c = middle;
        if (fanned || (first_hole[(size_t)i] < 0 && np > 4 && seen_from_middle(poly, c)))
        {
            const DrawIdx base = dl.vtx_index();
            dl.prim_reserve((size_t)np * 3, (size_t)np + 1);
            for (int k = 0; k < np; ++k)
                dl.prim_vtx(poly[(size_t)k], uv, col);
            dl.prim_vtx(c, uv, col);
            for (int a0 = np - 1, b = 0; b < np; a0 = b++)
            {
                dl.prim_idx(base + (DrawIdx)np);
                dl.prim_idx(base + (DrawIdx)a0);
                dl.prim_idx(base + (DrawIdx)b);
            }
            continue;
        }

        tris.clear();
        if (!ear_clip(poly, tris))
        {
            // No ear to be found: by bands, the bridges and all (each is
            // walked both ways, and counts for nothing).
            scan_rings.assign(1, &poly);
            scanned.clear();
            scan_fill(scan_rings, scanned);
            draw_scanned();
            continue;
        }

        const DrawIdx base = dl.vtx_index();
        dl.prim_reserve(tris.size(), (size_t)np);
        for (int k = 0; k < np; ++k)
            dl.prim_vtx(poly[(size_t)k], uv, col);
        for (size_t k = 0; k + 2 < tris.size(); k += 3)
        {
            dl.prim_idx(base + (DrawIdx)tris[k]);
            dl.prim_idx(base + (DrawIdx)tris[k + 1]);
            dl.prim_idx(base + (DrawIdx)tris[k + 2]);
        }
    }

    // ---- the fringes -------------------------------------------------------
    //
    // One strip per contour, holes included: a hole has an outline to soften
    // exactly as the outside does.
    for (int i = 0; i < (int)rings.size(); ++i)
    {
        const Offset& o = offs[(size_t)i];
        const int     n = (int)o.in.size();
        if (n < 3 || rings[(size_t)i].skip)
            continue;

        const DrawIdx base = dl.vtx_index();
        dl.prim_reserve((size_t)n * 6, (size_t)n * 2);
        for (int k = 0; k < n; ++k)
        {
            dl.prim_vtx(o.in[(size_t)k], uv, col);
            dl.prim_vtx(o.out[(size_t)k], uv, colt);
        }
        for (int a0 = n - 1, b = 0; b < n; a0 = b++)
        {
            const DrawIdx ia = base + (DrawIdx)(a0 * 2), oa = ia + 1;
            const DrawIdx ib = base + (DrawIdx)(b * 2),  ob = ib + 1;
            dl.prim_idx(ib); dl.prim_idx(ia); dl.prim_idx(oa);
            dl.prim_idx(oa); dl.prim_idx(ob); dl.prim_idx(ib);
        }
    }

    dl.prim_end();
}

//-----------------------------------------------------------------------------
// The SVG path subset
//-----------------------------------------------------------------------------

namespace {

struct Reader
{
    const char* s;

    void space()
    {
        while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n' || *s == ',')
            ++s;
    }

    bool number(float& out)
    {
        space();
        char* end = nullptr;
        const float v = strtof(s, &end);
        if (end == s)
            return false;
        s = end;
        out = v;
        return true;
    }

    // SVG allows a flag to be written without a separator, as in "a1 1 0 011 1".
    bool flag(bool& out)
    {
        space();
        if (*s != '0' && *s != '1')
            return false;
        out = *s == '1';
        ++s;
        return true;
    }
};

} // namespace

bool parse_svg_path(const char* d, Path& out, std::string* error)
{
    if (!d)
        return true;

    Reader r{ d };
    char   op = 0, prev_op = 0;
    Vec2   cur, start, last_c1, last_c2;
    bool   have_curve = false, have_quad = false;
    bool   closed = false;   // a Z with no moveto since

    auto fail = [&](const char* why) {
        if (error)
        {
            char buf[160];
            snprintf(buf, sizeof(buf), "%s at offset %d", why, (int)(r.s - d));
            *error = buf;
        }
        return false;
    };

    for (;;)
    {
        r.space();
        if (!*r.s)
            break;

        if (strchr("MmLlHhVvCcSsQqTtAaZz", *r.s))
        {
            // Nothing has a place to start from until a moveto says where.
            if (op == 0 && *r.s != 'M' && *r.s != 'm')
                return fail("a path starts with M or m");
            op = *r.s++;
        }
        else if (op == 0)
        {
            return fail("a path starts with M or m");
        }
        else
        {
            // A repeated command: another M is an L, and another m is an l.
            // A Z takes no numbers, so one after it is no command at all.
            if (op == 'M') op = 'L';
            else if (op == 'm') op = 'l';
            else if (op == 'Z' || op == 'z') return fail("Z takes no numbers");
        }

        const bool rel = op >= 'a' && op <= 'z';
        const char o   = (char)(rel ? op - 32 : op);
        float      a, b, c, e, f, g;

        // Drawing on after a Z starts a new subpath where the closed one
        // started, as SVG says, rather than adding to the closed contour.
        if (closed && o != 'M' && o != 'Z')
            out.move_to(start);
        closed = false;

        // S and T reflect the control point of a curve of their own kind just
        // before them; after anything else theirs is the current point.
        if (o != 'C' && o != 'S')
            have_curve = false;
        if (o != 'Q' && o != 'T')
            have_quad = false;

        switch (o)
        {
        case 'M':
            if (!r.number(a) || !r.number(b)) return fail("M wants two numbers");
            cur = rel ? Vec2(cur.x + a, cur.y + b) : Vec2(a, b);
            out.move_to(cur);
            start = cur;
            break;

        case 'L':
            if (!r.number(a) || !r.number(b)) return fail("L wants two numbers");
            cur = rel ? Vec2(cur.x + a, cur.y + b) : Vec2(a, b);
            out.line_to(cur);
            break;

        case 'H':
            if (!r.number(a)) return fail("H wants a number");
            cur = rel ? Vec2(cur.x + a, cur.y) : Vec2(a, cur.y);
            out.line_to(cur);
            break;

        case 'V':
            if (!r.number(a)) return fail("V wants a number");
            cur = rel ? Vec2(cur.x, cur.y + a) : Vec2(cur.x, a);
            out.line_to(cur);
            break;

        case 'C':
        {
            if (!r.number(a) || !r.number(b) || !r.number(c) ||
                !r.number(e) || !r.number(f) || !r.number(g))
                return fail("C wants six numbers");
            const Vec2 c1 = rel ? Vec2(cur.x + a, cur.y + b) : Vec2(a, b);
            const Vec2 c2 = rel ? Vec2(cur.x + c, cur.y + e) : Vec2(c, e);
            const Vec2 to = rel ? Vec2(cur.x + f, cur.y + g) : Vec2(f, g);
            out.cubic_to(c1, c2, to);
            last_c2 = c2;
            cur = to;
            have_curve = true;
            have_quad = false;
            break;
        }

        case 'S':
        {
            if (!r.number(c) || !r.number(e) || !r.number(f) || !r.number(g))
                return fail("S wants four numbers");
            const Vec2 c1 = have_curve
                ? Vec2(2.0f * cur.x - last_c2.x, 2.0f * cur.y - last_c2.y) : cur;
            const Vec2 c2 = rel ? Vec2(cur.x + c, cur.y + e) : Vec2(c, e);
            const Vec2 to = rel ? Vec2(cur.x + f, cur.y + g) : Vec2(f, g);
            out.cubic_to(c1, c2, to);
            last_c2 = c2;
            cur = to;
            have_curve = true;
            have_quad = false;
            break;
        }

        case 'Q':
        {
            if (!r.number(a) || !r.number(b) || !r.number(c) || !r.number(e))
                return fail("Q wants four numbers");
            const Vec2 c1 = rel ? Vec2(cur.x + a, cur.y + b) : Vec2(a, b);
            const Vec2 to = rel ? Vec2(cur.x + c, cur.y + e) : Vec2(c, e);
            out.quad_to(c1, to);
            last_c1 = c1;
            cur = to;
            have_quad = true;
            have_curve = false;
            break;
        }

        case 'T':
        {
            if (!r.number(c) || !r.number(e)) return fail("T wants two numbers");
            const Vec2 c1 = have_quad
                ? Vec2(2.0f * cur.x - last_c1.x, 2.0f * cur.y - last_c1.y) : cur;
            const Vec2 to = rel ? Vec2(cur.x + c, cur.y + e) : Vec2(c, e);
            out.quad_to(c1, to);
            last_c1 = c1;
            cur = to;
            have_quad = true;
            have_curve = false;
            break;
        }

        case 'A':
        {
            bool large = false, sweep = false;
            if (!r.number(a) || !r.number(b) || !r.number(c) ||
                !r.flag(large) || !r.flag(sweep) || !r.number(f) || !r.number(g))
                return fail("A wants three numbers, two flags and two numbers");
            const Vec2 to = rel ? Vec2(cur.x + f, cur.y + g) : Vec2(f, g);
            out.arc_to(to, a, b, c, large, sweep);
            cur = to;
            have_curve = have_quad = false;
            break;
        }

        case 'Z':
            out.close();
            cur = start;
            closed = true;
            break;

        default:
            return fail("unknown command");
        }

        prev_op = op;
        (void)prev_op;
    }
    return true;
}

} // namespace dil
