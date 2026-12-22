// Checks v7 stage 5's path geometry -- flattening, the SVG subset, the
// stroker and the tessellator -- ported onto dil/test.
// Same cases as path-test.cpp; each `{ ... }` block there is now its own
// registered DIL_TEST instead of a line in one hand-rolled tally.
//
//   tests\runtime-visuals\path-dtest.ps1
//
// Nothing is drawn: the draw list is filled on the CPU and its triangles are
// read back. Two things are asked of them.
//
//   * Coverage. A filled shape is rasterised by hand from the triangles -- the
//     winding of every one is counted at a point, and a point inside an odd
//     number of them is covered -- and compared with the answer worked out
//     from the shape's own definition.
//   * Area. A stroke of width w along a path of length L covers about w*L,
//     and the area of the triangles is a number that can be compared with it.
//
// Both are measured on the opaque part: the anti-aliased fringe is half a
// pixel of gradient either side of the true outline.
#include "dil/test/dil_test.h"

#include "dil/render/dil_font.h"
#include "dil/render/dil_path.h"

#include <math.h>
#include <stdio.h>

#include <string>
#include <vector>

namespace {

void check_near(float got, float want, float tol, const char* what)
{
    char msg[128];
    snprintf(msg, sizeof(msg), "%s: got %.3f, want %.3f +/- %.3f", what, (double)got, (double)want,
             (double)tol);
    EXPECT2(fabsf(got - want) <= tol, msg);
}

//-----------------------------------------------------------------------------
// Reading the triangles back
//-----------------------------------------------------------------------------

struct Tri
{
    dil::Vec2 a, b, c;
    uint8_t   alpha_a, alpha_b, alpha_c;
};

std::vector<Tri> triangles(const dil::DrawList& dl)
{
    std::vector<Tri> out;
    const auto& v = dl.vertices();
    const auto& i = dl.indices();
    for (size_t k = 0; k + 2 < i.size(); k += 3)
    {
        Tri t;
        t.a = v[i[k]].pos;
        t.b = v[i[k + 1]].pos;
        t.c = v[i[k + 2]].pos;
        t.alpha_a = (uint8_t)(v[i[k]].col >> 24);
        t.alpha_b = (uint8_t)(v[i[k + 1]].col >> 24);
        t.alpha_c = (uint8_t)(v[i[k + 2]].col >> 24);
        out.push_back(t);
    }
    return out;
}

float tri_area(const Tri& t)
{
    return fabsf((t.b.x - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (t.b.y - t.a.y)) * 0.5f;
}

// The area of the triangles whose three corners are all opaque: the shape
// itself, without the fringe fading round it.
float opaque_area(const std::vector<Tri>& ts)
{
    float a = 0.0f;
    for (const Tri& t : ts)
        if (t.alpha_a == 255 && t.alpha_b == 255 && t.alpha_c == 255)
            a += tri_area(t);
    return a;
}

bool in_tri(dil::Vec2 p, const Tri& t)
{
    auto side = [](dil::Vec2 a, dil::Vec2 b, dil::Vec2 q) {
        return (b.x - a.x) * (q.y - a.y) - (q.x - a.x) * (b.y - a.y);
    };
    const float d0 = side(t.a, t.b, p), d1 = side(t.b, t.c, p), d2 = side(t.c, t.a, p);
    const bool neg = d0 < 0.0f || d1 < 0.0f || d2 < 0.0f;
    const bool pos = d0 > 0.0f || d1 > 0.0f || d2 > 0.0f;
    return !(neg && pos);
}

// Whether a point is painted opaquely: inside at least one triangle all three
// of whose corners are opaque.
bool covered(dil::Vec2 p, const std::vector<Tri>& ts)
{
    for (const Tri& t : ts)
    {
        if (t.alpha_a != 255 || t.alpha_b != 255 || t.alpha_c != 255)
            continue;
        if (in_tri(p, t))
            return true;
    }
    return false;
}

// A fresh draw list with no clip and no transform, at one device pixel per
// unit: what everything below is measured in.
dil::DrawList make_list()
{
    dil::DrawList dl;
    dil::ClipRect all{ -10000.0f, -10000.0f, 10000.0f, 10000.0f };
    dl.begin(all);
    return dl;
}

const uint32_t kWhite = 0xFFFFFFFFu;

//-----------------------------------------------------------------------------
// The shapes the coverage checks are run against
//-----------------------------------------------------------------------------

// Whether a point is inside a polygon, by the same crossing count the
// tessellator's own containment test uses. The reference answer.
bool poly_has(const dil::Vec2* p, int n, dil::Vec2 q)
{
    bool in = false;
    for (int i = n - 1, j = 0; j < n; i = j++)
    {
        if ((p[j].y > q.y) != (p[i].y > q.y))
        {
            const float t = (q.y - p[j].y) / (p[i].y - p[j].y);
            if (q.x < p[j].x + t * (p[i].x - p[j].x))
                in = !in;
        }
    }
    return in;
}

// Walks a grid over a box and counts where the triangles and the reference
// disagree. Points within `skip` of an edge are not counted: that is where
// the fringe is, and the two answers are allowed to differ inside it.
struct Disagreement
{
    int tested = 0;
    int wrong  = 0;
};

template <class Ref, class Edge>
Disagreement sweep(const std::vector<Tri>& ts, dil::Vec2 lo, dil::Vec2 hi, float step,
                   Ref want, Edge near_edge)
{
    Disagreement d;
    for (float y = lo.y; y <= hi.y; y += step)
        for (float x = lo.x; x <= hi.x; x += step)
        {
            const dil::Vec2 p(x, y);
            if (near_edge(p))
                continue;
            ++d.tested;
            if (covered(p, ts) != want(p))
                ++d.wrong;
        }
    return d;
}

//-----------------------------------------------------------------------------
// flattening
//-----------------------------------------------------------------------------

DIL_TEST(Path, flattening_a_line)
{
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(0.0f, 0.0f));
    p.line_to(dil::Vec2(100.0f, 0.0f));
    EXPECT2(p.contour_count() == 1, "a line is one contour");
    EXPECT2(p.contour_size(0) == 2, "and two points");

    p.move_to(dil::Vec2(0.0f, 50.0f));
    EXPECT2(p.contour_count() == 2, "move_to starts another contour");

    // A point on top of the last one is not a segment.
    p.line_to(dil::Vec2(0.0f, 50.0f));
    EXPECT2(p.contour_size(1) == 1, "a repeated point is dropped");
}

DIL_TEST(Path, flattening_an_arc)
{
    // A half-circle drawn as an arc: every point on it is the radius from the
    // centre, and the tolerance says how far off that it may be.
    dil::Path p;
    p.set_tolerance(0.25f);
    p.arc_centre(dil::Vec2(0.0f, 0.0f), 100.0f, 0.0f, 180.0f);

    float worst = 0.0f;
    const dil::Vec2* pts = p.contour(0);
    const int n = p.contour_size(0);
    for (int i = 0; i + 1 < n; ++i)
    {
        // The midpoint of a chord is where a flattened arc strays furthest.
        const dil::Vec2 m((pts[i].x + pts[i + 1].x) * 0.5f, (pts[i].y + pts[i + 1].y) * 0.5f);
        const float d = fabsf(sqrtf(m.x * m.x + m.y * m.y) - 100.0f);
        worst = d > worst ? d : worst;
    }
    check_near(worst, 0.0f, 0.25f, "an arc is flattened to within its tolerance");
    EXPECT2(n < 60, "and does not use more points than it needs");
}

DIL_TEST(Path, flattening_a_straight_cubic)
{
    // A cubic that is really a straight line needs no subdivision at all.
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(0.0f, 0.0f));
    p.cubic_to(dil::Vec2(30.0f, 0.0f), dil::Vec2(60.0f, 0.0f), dil::Vec2(90.0f, 0.0f));
    EXPECT2(p.contour_size(0) == 2, "a straight cubic is one segment");
}

DIL_TEST(Path, flattening_a_cubic_that_loops_along_its_chord)
{
    // Control points almost on the chord's line but far past its ends: the
    // curve swings out to x = 28 and back, a loop. Measured off the chord, the
    // control points said "nearly straight" and it was cut into 2 segments,
    // 28 px out.
    const dil::Vec2 a(0.0f, 0.0f), c0(100.0f, 1.0f), c1(-100.0f, 1.0f), e(1.0f, 0.0f);
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(a);
    p.cubic_to(c0, c1, e);
    const dil::Vec2* pts = p.contour(0);
    const int        n   = p.contour_size(0);
    float worst = 0.0f;
    for (int k = 0; k <= 400; ++k)
    {
        const float t = (float)k / 400.0f, u = 1.0f - t;
        const float b0 = u * u * u, b1 = 3.0f * u * u * t, b2 = 3.0f * u * t * t, b3 = t * t * t;
        const dil::Vec2 q(b0 * a.x + b1 * c0.x + b2 * c1.x + b3 * e.x, b0 * a.y + b1 * c0.y + b2 * c1.y + b3 * e.y);
        float best = 1e9f;
        for (int i = 0; i + 1 < n; ++i)
        {
            const float dx = pts[i + 1].x - pts[i].x, dy = pts[i + 1].y - pts[i].y;
            const float L  = dx * dx + dy * dy;
            float       s  = L > 0.0f ? ((q.x - pts[i].x) * dx + (q.y - pts[i].y) * dy) / L : 0.0f;
            s              = s < 0.0f ? 0.0f : (s > 1.0f ? 1.0f : s);
            const float ex = q.x - pts[i].x - s * dx, ey = q.y - pts[i].y - s * dy;
            const float d  = sqrtf(ex * ex + ey * ey);
            best           = d < best ? d : best;
        }
        worst = best > worst ? best : worst;
    }
    check_near(worst, 0.0f, 0.25f, "a looping cubic is flattened to within its tolerance");
}

//-----------------------------------------------------------------------------
// the SVG subset
//-----------------------------------------------------------------------------

DIL_TEST(Path, svg_a_simple_path)
{
    dil::Path p;
    p.set_tolerance(0.25f);
    std::string err;
    const bool ok = dil::parse_svg_path("M 10 10 L 90 10 L 90 90 Z", p, &err);
    VERIFY2(ok, "a simple path parses: " + err);
    COMPARE(p.contour_count(), 1);
    COMPARE(p.contour_size(0), 3);
    EXPECT2(p.contour_closed(0), "closed by Z");
}

DIL_TEST(Path, svg_relative_commands)
{
    // Relative commands, a shorthand cubic, and flags written without
    // separators -- all three things an SVG string does that a naive reader
    // gets wrong.
    dil::Path p;
    p.set_tolerance(0.25f);
    std::string err;
    const bool ok = dil::parse_svg_path("m10 10 h80 v80 h-80 z", p, &err);
    VERIFY2(ok, "relative commands parse: " + err);
    VERIFY2(p.contour_size(0) == 4, "h and v each add a point");
    const dil::Vec2* q = p.contour(0);
    check_near(q[2].x, 90.0f, 0.001f, "h then v lands right");
    check_near(q[2].y, 90.0f, 0.001f, "h then v lands down");
}

DIL_TEST(Path, svg_arc_run_together_flags)
{
    dil::Path p;
    p.set_tolerance(0.25f);
    std::string err;
    // A quarter circle as an arc, its flags run together, as SVG allows.
    const bool ok = dil::parse_svg_path("M0 100a100 100 0 0150 -87", p, &err);
    VERIFY2(ok, "an arc with run-together flags parses: " + err);
    VERIFY2(p.contour_count() == 1, "one contour");
    const int n = p.contour_size(0);
    const dil::Vec2* q = p.contour(0);
    check_near(q[n - 1].x, 50.0f, 0.01f, "an arc ends where it was told (x)");
    check_near(q[n - 1].y, 13.0f, 0.01f, "an arc ends where it was told (y)");
}

DIL_TEST(Path, svg_arc_to_its_own_start_is_omitted)
{
    // SVG F.6.2: an arc whose end is its start is no segment at all. It came
    // out as a point on top of the last one, which the stroker bulged at.
    dil::Path p;
    VERIFY2(dil::parse_svg_path("M10 10 L50 10 A5 5 0 0 1 50 10 L50 50", p), "parses");
    VERIFY2(p.contour_count() == 1, "one contour");
    EXPECT2(p.contour_size(0) == 3, "three points, none repeated: " + std::to_string(p.contour_size(0)));
    const dil::Vec2* q = p.contour(0);
    for (int i = 1; i < p.contour_size(0); ++i)
        EXPECT2(q[i].x != q[i - 1].x || q[i].y != q[i - 1].y, "no point on top of the one before");
}

DIL_TEST(Path, svg_errors)
{
    dil::Path p;
    std::string err;
    EXPECT2(!dil::parse_svg_path("L 10 10", p, &err), "a path must start with a command");
    EXPECT2(!err.empty(), "and says why");

    dil::Path p2;
    std::string err2;
    EXPECT2(!dil::parse_svg_path("M 10", p2, &err2), "M with one number is refused");
}

namespace {

// Whether two paths came out the same, point for point.
bool same_path(const dil::Path& a, const dil::Path& b)
{
    if (a.contour_count() != b.contour_count())
        return false;
    for (int c = 0; c < a.contour_count(); ++c)
    {
        if (a.contour_size(c) != b.contour_size(c))
            return false;
        for (int i = 0; i < a.contour_size(c); ++i)
            if (fabsf(a.contour(c)[i].x - b.contour(c)[i].x) > 0.001f ||
                fabsf(a.contour(c)[i].y - b.contour(c)[i].y) > 0.001f)
                return false;
    }
    return true;
}

struct SmoothRow { const char* tag; const char* smooth; const char* spelled; };

} // namespace

// S and T after a line: SVG says the reflected control point is then the
// current point, not one left over from an earlier curve.
DIL_TEST_ROWS(Path, svg_smooth_after_a_line, SmoothRow,
              { "S after L", "M 0 0 C 0 30 20 0 10 10 L 40 20 S 60 40 60 60",
                "M 0 0 C 0 30 20 0 10 10 L 40 20 C 40 20 60 40 60 60" },
              { "T after L", "M 0 0 Q 30 0 10 10 L 40 20 T 60 60",
                "M 0 0 Q 30 0 10 10 L 40 20 Q 40 20 60 60" },
              { "S after H", "M 0 0 C 0 30 20 0 10 10 H 40 S 60 40 60 60",
                "M 0 0 C 0 30 20 0 10 10 H 40 C 40 10 60 40 60 60" })
{
    dil::Path a, b;
    a.set_tolerance(0.25f);
    b.set_tolerance(0.25f);
    std::string err;
    VERIFY2(dil::parse_svg_path(row.smooth, a, &err), "parses: " + err);
    VERIFY2(dil::parse_svg_path(row.spelled, b, &err), "parses: " + err);
    EXPECT2(same_path(a, b), "the shorthand draws what the curve written out does");
}

DIL_TEST(Path, svg_drawing_on_after_z)
{
    // A new subpath starts where the closed one did.
    dil::Path p;
    p.set_tolerance(0.25f);
    std::string err;
    VERIFY2(dil::parse_svg_path("M10 10 L50 10 L50 50 Z L10 90", p, &err), "parses: " + err);
    VERIFY2(p.contour_count() == 2, "a triangle and a line");
    COMPARE(p.contour_size(0), 3);
    EXPECT2(p.contour_closed(0), "the triangle is closed");
    COMPARE(p.contour_size(1), 2);
    EXPECT2(!p.contour_closed(1), "the line is not");
    check_near(p.contour(1)[0].x, 10.0f, 0.001f, "the line starts at the subpath's start (x)");
    check_near(p.contour(1)[0].y, 10.0f, 0.001f, "the line starts at the subpath's start (y)");
    check_near(p.contour(1)[1].y, 90.0f, 0.001f, "and goes where it was told");
}

DIL_TEST(Path, svg_numbers_after_z)
{
    // Z takes none: refused, rather than read as Z again for ever.
    dil::Path p;
    std::string err;
    EXPECT2(!dil::parse_svg_path("M0 0 L10 0 L10 10 Z 5 5", p, &err), "refused");
    EXPECT2(!err.empty(), "and says why");
}

//-----------------------------------------------------------------------------
// filling
//-----------------------------------------------------------------------------


DIL_TEST(Path, fill_a_convex_shape)
{
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(20.0f, 20.0f));
    p.line_to(dil::Vec2(120.0f, 20.0f));
    p.line_to(dil::Vec2(120.0f, 90.0f));
    p.line_to(dil::Vec2(20.0f, 90.0f));
    p.close();
    dil::fill_path(dl, p, kWhite, dil::FillRule::OddEven);

    const std::vector<Tri> ts = triangles(dl);
    // The opaque part stops half a pixel inside the outline.
    check_near(opaque_area(ts), 99.0f * 69.0f, 40.0f, "a rectangle's fill covers its area");
}

DIL_TEST(Path, fill_concave)
{
    // An L. The notch is what a fan over the outline would fill in and an
    // ear-clipping tessellator must not.
    const dil::Vec2 L[] = {
        { 20.0f, 20.0f }, { 60.0f, 20.0f }, { 60.0f, 60.0f },
        { 100.0f, 60.0f }, { 100.0f, 100.0f }, { 20.0f, 100.0f },
    };
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(L[0]);
    for (int i = 1; i < 6; ++i)
        p.line_to(L[i]);
    p.close();
    dil::fill_path(dl, p, kWhite, dil::FillRule::OddEven);

    const std::vector<Tri> ts = triangles(dl);
    const Disagreement d = sweep(
        ts, dil::Vec2(10.0f, 10.0f), dil::Vec2(110.0f, 110.0f), 1.0f,
        [&](dil::Vec2 q) { return poly_has(L, 6, q); },
        [&](dil::Vec2 q) {
            // Within a pixel and a half of any edge, where the fringe is.
            for (int i = 5, j = 0; j < 6; i = j++)
            {
                const dil::Vec2 a = L[i], b = L[j];
                const float dx = b.x - a.x, dy = b.y - a.y;
                const float l2 = dx * dx + dy * dy;
                float t = l2 > 0.0f ? ((q.x - a.x) * dx + (q.y - a.y) * dy) / l2 : 0.0f;
                t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
                const float ex = a.x + dx * t - q.x, ey = a.y + dy * t - q.y;
                if (ex * ex + ey * ey < 1.5f * 1.5f)
                    return true;
            }
            return false;
        });
    VERIFY2(d.tested > 4000, "the L was swept properly");
    EXPECT2(d.wrong == 0, "a concave fill covers exactly the shape");
}

struct HoleRow { const char* tag; int rule; };

DIL_TEST_ROWS(Path, fill_a_hole, HoleRow, { "odd-even", 0 }, { "winding", 1 })
{
    // A square with a square hole, the hole wound the other way.
    const dil::Vec2 outer[] = {
        { 20.0f, 20.0f }, { 120.0f, 20.0f }, { 120.0f, 120.0f }, { 20.0f, 120.0f },
    };
    const dil::Vec2 innerp[] = {
        { 50.0f, 50.0f }, { 50.0f, 90.0f }, { 90.0f, 90.0f }, { 90.0f, 50.0f },
    };

    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(outer[0]);
    for (int i = 1; i < 4; ++i) p.line_to(outer[i]);
    p.close();
    p.move_to(innerp[0]);
    for (int i = 1; i < 4; ++i) p.line_to(innerp[i]);
    p.close();
    dil::fill_path(dl, p, kWhite, row.rule ? dil::FillRule::Winding : dil::FillRule::OddEven);

    const std::vector<Tri> ts = triangles(dl);
    const Disagreement d = sweep(
        ts, dil::Vec2(10.0f, 10.0f), dil::Vec2(130.0f, 130.0f), 1.0f,
        [&](dil::Vec2 q) { return poly_has(outer, 4, q) && !poly_has(innerp, 4, q); },
        [&](dil::Vec2 q) {
            const float m = 2.0f;
            const bool near_out = fabsf(q.x - 20.0f) < m || fabsf(q.x - 120.0f) < m ||
                                  fabsf(q.y - 20.0f) < m || fabsf(q.y - 120.0f) < m;
            const bool near_in = fabsf(q.x - 50.0f) < m || fabsf(q.x - 90.0f) < m ||
                                 fabsf(q.y - 50.0f) < m || fabsf(q.y - 90.0f) < m;
            // Only near the hole's edge where the hole actually is.
            return near_out || (near_in && q.x > 46.0f && q.x < 94.0f && q.y > 46.0f && q.y < 94.0f);
        });
    EXPECT2(d.wrong == 0, "a hole is left out under the fill rule");
}

namespace {

// A square from (x0, y0) to (x1, y1), clockwise on screen or the other way.
void square(dil::Path& p, float x0, float y0, float x1, float y1, bool cw)
{
    p.move_to(dil::Vec2(x0, y0));
    if (cw)
    {
        p.line_to(dil::Vec2(x1, y0));
        p.line_to(dil::Vec2(x1, y1));
        p.line_to(dil::Vec2(x0, y1));
    }
    else
    {
        p.line_to(dil::Vec2(x0, y1));
        p.line_to(dil::Vec2(x1, y1));
        p.line_to(dil::Vec2(x1, y0));
    }
    p.close();
}

// How many opaque triangles a point is in: more than one paints it twice,
// which a translucent fill shows.
int layers_at(dil::Vec2 q, const std::vector<Tri>& ts)
{
    int n = 0;
    for (const Tri& t : ts)
        if (t.alpha_a == 255 && t.alpha_b == 255 && t.alpha_c == 255 && in_tri(q, t))
            ++n;
    return n;
}

} // namespace

DIL_TEST(Path, fill_nested_same_direction_winding)
{
    // Under the non-zero rule a square inside another wound the same way is
    // no edge: all of it is filled, once.
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    square(p, 20.0f, 20.0f, 120.0f, 120.0f, true);
    square(p, 50.0f, 50.0f, 90.0f, 90.0f, true);
    dil::fill_path(dl, p, kWhite, dil::FillRule::Winding);

    const std::vector<Tri> ts = triangles(dl);
    COMPARE(layers_at(dil::Vec2(72.3f, 66.1f), ts), 1);
    COMPARE(layers_at(dil::Vec2(30.3f, 66.1f), ts), 1);
    check_near(opaque_area(ts), 99.0f * 99.0f, 60.0f, "the outer square's area, once");
}

DIL_TEST(Path, fill_winding_two_deep_then_back)
{
    // Clockwise, clockwise, then anticlockwise inside both: the winding in
    // the innermost is 1, so it stays filled; under odd-even it is a hole.
    for (int rule = 0; rule < 2; ++rule)
    {
        dil::DrawList dl = make_list();
        dil::Path p;
        p.set_tolerance(0.25f);
        square(p, 10.0f, 10.0f, 130.0f, 130.0f, true);
        square(p, 30.0f, 30.0f, 110.0f, 110.0f, true);
        square(p, 55.0f, 55.0f, 85.0f, 85.0f, false);
        dil::fill_path(dl, p, kWhite, rule ? dil::FillRule::Winding : dil::FillRule::OddEven);

        const std::vector<Tri> ts = triangles(dl);
        // Off the diagonals, which two triangles of a square share.
        const dil::Vec2 mid(72.3f, 66.1f), ring(20.3f, 66.1f), between(40.3f, 66.1f);
        if (rule)
        {
            EXPECT2(layers_at(mid, ts) == 1, "winding: the innermost is filled, once");
            EXPECT2(layers_at(between, ts) == 1, "winding: between the inner two, once");
        }
        else
        {
            EXPECT2(layers_at(mid, ts) == 1, "odd-even: three deep is filled");
            EXPECT2(layers_at(between, ts) == 0, "odd-even: two deep is not");
        }
        EXPECT2(layers_at(ring, ts) == 1, "the outer band is filled");
    }
}

DIL_TEST(Path, fill_two_separate_shapes)

{
    // Wound the same way, side by side: neither is a hole in the other.
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(20.0f, 20.0f));
    p.line_to(dil::Vec2(60.0f, 20.0f));
    p.line_to(dil::Vec2(60.0f, 60.0f));
    p.line_to(dil::Vec2(20.0f, 60.0f));
    p.close();
    p.move_to(dil::Vec2(100.0f, 20.0f));
    p.line_to(dil::Vec2(140.0f, 20.0f));
    p.line_to(dil::Vec2(140.0f, 60.0f));
    p.line_to(dil::Vec2(100.0f, 60.0f));
    p.close();
    dil::fill_path(dl, p, kWhite, dil::FillRule::OddEven);

    const std::vector<Tri> ts = triangles(dl);
    EXPECT2(covered(dil::Vec2(40.0f, 40.0f), ts), "the first square is filled");
    EXPECT2(covered(dil::Vec2(120.0f, 40.0f), ts), "and so is the second");
    EXPECT2(!covered(dil::Vec2(80.0f, 40.0f), ts), "and the gap between them is not");
    check_near(opaque_area(ts), 2.0f * 39.0f * 39.0f, 60.0f, "both squares' worth of area");
}

namespace {

// A circle of 64 points, clockwise on screen or the other way.
void circle(dil::Path& p, float cx, float cy, float r, bool cw)
{
    for (int i = 0; i < 64; ++i)
    {
        const float a = (cw ? 1.0f : -1.0f) * 6.2831853f * (float)i / 64.0f;
        const dil::Vec2 q(cx + r * cosf(a), cy + r * sinf(a));
        if (i == 0)
            p.move_to(q);
        else
            p.line_to(q);
    }
    p.close();
}

struct Hole
{
    float x, y, r;
};

// Points of a grid over a circle of radius 100 at (100, 100) with round holes
// in it that come out painted other than once inside the ring and never in a
// hole; within 2 px of an edge is the fringe's and not counted.
int wrong_in_holed_circle(const std::vector<Tri>& ts, const std::vector<Hole>& holes, float step)
{
    int wrong = 0;
    for (float y = 1.3f; y < 200.0f; y += step)
        for (float x = 1.1f; x < 200.0f; x += step)
        {
            const float d = hypotf(x - 100.0f, y - 100.0f);
            if (fabsf(d - 100.0f) < 2.0f)
                continue;
            bool edge = false, in_hole = false;
            for (const Hole& h : holes)
            {
                const float dh = hypotf(x - h.x, y - h.y);
                edge    = edge || fabsf(dh - h.r) < 2.0f;
                in_hole = in_hole || dh < h.r;
            }
            if (edge)
                continue;
            if (layers_at(dil::Vec2(x, y), ts) != (d < 100.0f && !in_hole ? 1 : 0))
                ++wrong;
        }
    return wrong;
}

} // namespace

DIL_TEST(Path, fill_off_centre_hole)
{
    // The hole's rightmost point is nearer the outer circle's far side: a
    // bridge to the nearest outer point ran back across the hole, and the
    // hole was filled (rendering review 2026-10-25b).
    const std::vector<Hole> holes = { { 60.0f, 100.0f, 30.0f } };
    for (int rule = 0; rule < 2; ++rule)
    {
        dil::DrawList dl = make_list();
        dil::Path p;
        p.set_tolerance(0.25f);
        circle(p, 100.0f, 100.0f, 100.0f, true);
        circle(p, holes[0].x, holes[0].y, holes[0].r, false);
        dil::fill_path(dl, p, kWhite, rule ? dil::FillRule::Winding : dil::FillRule::OddEven);
        COMPARE(wrong_in_holed_circle(triangles(dl), holes, 2.0f), 0);
    }
}

DIL_TEST(Path, fill_many_holes)
{
    // One to four holes at random places (a fixed seed): each bridge must
    // clear the outline, its own hole and the holes still to be bridged.
    // 111 of these 200 came out wrong before.
    uint32_t seed = 12345u;
    auto rnd = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return (float)((seed >> 8) & 0xFFFFFFu) / 16777216.0f;
    };
    int bad = 0;
    for (int trial = 0; trial < 200; ++trial)
    {
        std::vector<Hole> holes;
        const int want = 1 + (int)(rnd() * 4.0f);
        for (int tries = 0; tries < 200 && (int)holes.size() < want; ++tries)
        {
            const Hole h{ 100.0f + (rnd() * 2.0f - 1.0f) * 80.0f, 100.0f + (rnd() * 2.0f - 1.0f) * 80.0f,
                          6.0f + rnd() * 25.0f };
            bool fits = hypotf(h.x - 100.0f, h.y - 100.0f) + h.r <= 94.0f;
            for (const Hole& o : holes)
                fits = fits && hypotf(h.x - o.x, h.y - o.y) >= h.r + o.r + 6.0f;
            if (fits)
                holes.push_back(h);
        }
        dil::DrawList dl = make_list();
        dil::Path p;
        p.set_tolerance(0.25f);
        circle(p, 100.0f, 100.0f, 100.0f, true);
        for (const Hole& h : holes)
            circle(p, h.x, h.y, h.r, false);
        dil::fill_path(dl, p, kWhite, dil::FillRule::OddEven);
        if (wrong_in_holed_circle(triangles(dl), holes, 3.0f) != 0)
            ++bad;
    }
    COMPARE(bad, 0);
}

// Outlines with hundreds of reflex corners -- a filled chart's jagged top, a
// star's inner points -- go through the ear clipper's grid over its reflex
// vertices (review 2026-11-05d: the clip was cubic in them, 160 ms for a
// plotted area of 8000 points). The grid only narrows which vertices an ear
// is tested against; the fill must cover the same shape.
struct ManyRow { const char* tag; int star; };

DIL_TEST_ROWS(Path, fill_an_outline_with_many_reflex_corners, ManyRow, { "chart", 0 }, { "star", 1 })
{
    std::vector<dil::Vec2> pts;
    if (row.star)
    {
        for (int i = 0; i < 2 * 300; ++i)
        {
            const float a = (float)i * 3.14159265f / 300.0f;
            const float r = (i & 1) ? 120.0f : 290.0f;
            pts.push_back(dil::Vec2(300.0f + r * cosf(a), 300.0f + r * sinf(a)));
        }
    }
    else
    {
        // Jagged, though not into hairpins a pixel wide: the fill's half-pixel
        // inset of one of those crosses itself, which is a limit of its own.
        uint32_t seed = 777u;
        pts.push_back(dil::Vec2(0.0f, 300.0f));
        for (int i = 0; i <= 200; ++i)
        {
            seed = seed * 1664525u + 1013904223u;
            const float jitter = (float)((seed >> 8) & 0xFFFFu) / 65536.0f * 12.0f;
            pts.push_back(dil::Vec2(3.0f * (float)i, 120.0f + 60.0f * sinf((float)i * 0.09f) + jitter));
        }
        pts.push_back(dil::Vec2(600.0f, 300.0f));
    }
    const int n = (int)pts.size();

    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(pts[0]);
    for (int i = 1; i < n; ++i)
        p.line_to(pts[(size_t)i]);
    p.close();
    dil::fill_path(dl, p, kWhite, dil::FillRule::OddEven);

    const std::vector<Tri> ts = triangles(dl);
    const Disagreement d = sweep(
        ts, dil::Vec2(1.0f, 1.0f), dil::Vec2(599.0f, 599.0f), 3.0f,
        [&](dil::Vec2 q) { return poly_has(pts.data(), n, q); },
        [&](dil::Vec2 q) {
            for (int i = n - 1, j = 0; j < n; i = j++)
            {
                const dil::Vec2 a = pts[(size_t)i], b = pts[(size_t)j];
                const float dx = b.x - a.x, dy = b.y - a.y;
                const float l2 = dx * dx + dy * dy;
                float t = l2 > 0.0f ? ((q.x - a.x) * dx + (q.y - a.y) * dy) / l2 : 0.0f;
                t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
                const float ex = a.x + dx * t - q.x, ey = a.y + dy * t - q.y;
                if (ex * ex + ey * ey < 1.5f * 1.5f)
                    return true;
            }
            return false;
        });
    VERIFY2(d.tested > 10000, "the outline was swept properly");
    COMPARE(d.wrong, 0);
}

//-----------------------------------------------------------------------------
// stroking
//-----------------------------------------------------------------------------

DIL_TEST(Path, stroke_a_straight_line)
{
    // A straight line, flat-capped: the stroke is exactly w by L.
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(20.0f, 50.0f));
    p.line_to(dil::Vec2(220.0f, 50.0f));

    dil::StrokeStyle s;
    s.width = 8.0f;
    dil::stroke_path(dl, p, kWhite, s);

    const std::vector<Tri> ts = triangles(dl);
    // The opaque core is a pixel narrower and a pixel shorter than the stroke:
    // half a pixel of fringe either side, and across either end.
    check_near(opaque_area(ts), 199.0f * 7.0f, 6.0f, "a straight stroke covers w by L");
    EXPECT2(covered(dil::Vec2(120.0f, 50.0f), ts), "its middle is painted");
    EXPECT2(!covered(dil::Vec2(120.0f, 60.0f), ts), "and outside it is not");
    EXPECT2(!covered(dil::Vec2(10.0f, 50.0f), ts), "a flat cap does not overshoot");
}

DIL_TEST(Path, stroke_a_square_cap)
{
    // A square cap reaches half a width past each end.
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(20.0f, 50.0f));
    p.line_to(dil::Vec2(220.0f, 50.0f));

    dil::StrokeStyle s;
    s.width = 8.0f;
    s.cap   = dil::Cap::Square;
    dil::stroke_path(dl, p, kWhite, s);

    const std::vector<Tri> ts = triangles(dl);
    EXPECT2(covered(dil::Vec2(18.0f, 50.0f), ts), "a square cap reaches past the end");
    check_near(opaque_area(ts), 207.0f * 7.0f, 6.0f, "and adds a width of area");
}

DIL_TEST(Path, stroke_a_round_cap)
{
    // A round cap is a half-disc: it reaches past the end, and its corners do
    // not.
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(50.0f, 50.0f));
    p.line_to(dil::Vec2(200.0f, 50.0f));

    dil::StrokeStyle s;
    s.width = 20.0f;
    s.cap   = dil::Cap::Round;
    dil::stroke_path(dl, p, kWhite, s);

    const std::vector<Tri> ts = triangles(dl);
    EXPECT2(covered(dil::Vec2(44.0f, 50.0f), ts), "a round cap reaches past the end");
    EXPECT2(!covered(dil::Vec2(42.0f, 41.0f), ts), "but not into the corner");
    // A rectangle plus two half-discs, all a pixel in.
    const float want = 150.0f * 19.0f + 3.14159265f * 9.5f * 9.5f;
    check_near(opaque_area(ts), want, want * 0.03f, "and adds a disc of area");
}

DIL_TEST(Path, stroke_flat_end_fades_across_it)
{
    // A flat end fades as the sides do, half a pixel in and half out from
    // where the line stops, so a dash L long inks L. The whole fade sat
    // outside, and the gap of a dotted line stayed grey.
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(20.0f, 50.0f));
    p.line_to(dil::Vec2(220.0f, 50.0f));

    dil::StrokeStyle s;
    s.width = 8.0f;
    dil::stroke_path(dl, p, kWhite, s);

    float lo = 1e9f, hi = -1e9f, lo_ink = 1e9f, hi_ink = -1e9f;
    for (const auto& v : dl.vertices())
    {
        lo = v.pos.x < lo ? v.pos.x : lo;
        hi = v.pos.x > hi ? v.pos.x : hi;
        if ((v.col >> 24) == 0xFFu)
        {
            lo_ink = v.pos.x < lo_ink ? v.pos.x : lo_ink;
            hi_ink = v.pos.x > hi_ink ? v.pos.x : hi_ink;
        }
    }
    check_near(lo, 19.5f, 0.01f, "the start fades out to half a pixel before it");
    check_near(hi, 220.5f, 0.01f, "the end fades out to half a pixel past it");
    check_near(lo_ink, 20.5f, 0.01f, "and is solid from half a pixel in");
    check_near(hi_ink, 219.5f, 0.01f, "to half a pixel before the end");
}

DIL_TEST(Path, a_dash_pattern_far_too_fine_for_the_path_draws_it_solid)
{
    // the reference's rule:
    // a path more than 10000 periods of its pattern across is stroked solid.
    // Dashed here, a 1000 px line with a 1e-6 px pattern (a Canvas lineWidth
    // of 1e-6 and setLineDash([1, 1])) was cut into half a billion runs and
    // the frame never came back. A period of 1e-3 -- a million runs, 100
    // times the limit -- is what is checked, so the old code fails here
    // rather than hanging the suite.
    dil::Path line;
    line.move_to(dil::Vec2(0.0f, 0.0f));
    line.line_to(dil::Vec2(1000.0f, 0.0f));

    dil::Path d;
    const float fine[] = { 5e-4f, 5e-4f };
    dil::dash_path(line, fine, 2, 0.0f, d);
    EXPECT2(d.contour_count() == 1 && d.contour_size(0) == 2, "a far too fine pattern leaves the line whole");

    // 1000 px over a period of 0.1 is 10000 periods: still dashed, 10000 runs.
    const float at_limit[] = { 0.05f, 0.05f };
    dil::dash_path(line, at_limit, 2, 0.0f, d);
    char msg[96];
    snprintf(msg, sizeof msg, "at the limit it is still dashed (%d runs)", d.contour_count());
    EXPECT2(d.contour_count() >= 9990 && d.contour_count() <= 10010, msg);   // float steps drift a run or two
}

DIL_TEST(Path, stroke_sharp_turn_of_short_segments_has_no_spike)
{
    // Two segments 20 long meeting at about 11 degrees: the inner rails meet
    // 50 px down the bisector, past both segments' far ends (y 50). Stood
    // there, the inner side was a spike out of the bottom of the stroke --
    // what two flattened arcs meeting in a cusp drew. It turns about the
    // corner instead, for every join, a miter that is kept included.
    for (dil::Join j : { dil::Join::Bevel, dil::Join::Miter, dil::Join::Round })
    {
        dil::DrawList dl = make_list();
        dil::Path p;
        p.set_tolerance(0.25f);
        p.move_to(dil::Vec2(50.0f, 50.0f));
        p.line_to(dil::Vec2(52.0f, 30.0f));
        p.line_to(dil::Vec2(54.0f, 50.0f));

        dil::StrokeStyle s;
        s.width       = 10.0f;
        s.join        = j;
        s.miter_limit = 100.0f;
        dil::stroke_path(dl, p, kWhite, s);

        float most = -1e9f, least = 1e9f;
        for (const auto& v : dl.vertices())
        {
            most  = v.pos.y > most ? v.pos.y : most;
            least = v.pos.y < least ? v.pos.y : least;
        }
        const char* name = j == dil::Join::Bevel ? "bevel" : j == dil::Join::Miter ? "miter" : "round";
        EXPECT2(most < 56.0f, std::string(name) + ": the stroke reaches y " + std::to_string(most) +
                                  "; its ends are at 50, half a width and a fringe on");
        if (j == dil::Join::Miter)
            EXPECT2(least < -20.0f, "and the miter's tip is kept, up at y " + std::to_string(least));
    }
}

DIL_TEST(Path, stroke_joins)
{
    // A right angle. A miter join fills the corner out to the point; a bevel
    // cuts it off, so the bevel covers less.
    auto corner = [](dil::Join j) {
        dil::DrawList dl = make_list();
        dil::Path p;
        p.set_tolerance(0.25f);
        p.move_to(dil::Vec2(50.0f, 50.0f));
        p.line_to(dil::Vec2(150.0f, 50.0f));
        p.line_to(dil::Vec2(150.0f, 150.0f));

        dil::StrokeStyle s;
        s.width = 20.0f;
        s.join  = j;
        dil::stroke_path(dl, p, kWhite, s);
        return triangles(dl);
    };

    const std::vector<Tri> miter = corner(dil::Join::Miter);
    const std::vector<Tri> bevel = corner(dil::Join::Bevel);
    const std::vector<Tri> round = corner(dil::Join::Round);

    // The far corner of the miter, just inside its point.
    EXPECT2(covered(dil::Vec2(158.0f, 42.0f), miter), "a miter fills its corner");
    EXPECT2(!covered(dil::Vec2(158.0f, 42.0f), bevel), "a bevel cuts the corner off");

    const float am = opaque_area(miter), ab = opaque_area(bevel), ar = opaque_area(round);
    EXPECT2(am > ar && ar > ab, "a round join falls between a miter and a bevel");

    // On a right angle the miter point is one rail half-width out along each
    // normal, so what it adds beyond the bevel chord is the triangle with
    // those two as its legs.
    check_near(am - ab, 0.5f * 9.5f * 9.5f, 3.0f, "the miter's extra area is the corner triangle");
}

DIL_TEST(Path, stroke_miter_limit)
{
    // A miter past the limit falls back to a bevel rather than reaching to a
    // point several widths beyond the corner.
    //
    // The turn is 120 degrees, where the miter reaches 1/cos(60) = 2 rail
    // half-widths out: a limit of 4 keeps it and one of 1.5 cuts it. How far
    // the corner reaches is the rightmost vertex, since the corner is the
    // rightmost thing in the path.
    auto reach = [](float limit) {
        dil::DrawList dl = make_list();
        dil::Path p;
        p.set_tolerance(0.25f);
        p.move_to(dil::Vec2(50.0f, 100.0f));
        p.line_to(dil::Vec2(200.0f, 100.0f));
        p.line_to(dil::Vec2(125.0f, 230.0f));

        dil::StrokeStyle s;
        s.width       = 11.0f;
        s.join        = dil::Join::Miter;
        s.miter_limit = limit;
        dil::stroke_path(dl, p, kWhite, s);

        float hi = -1e9f;
        for (const auto& v : dl.vertices())
            hi = v.pos.x > hi ? v.pos.x : hi;
        return hi;
    };

    const float kept = reach(4.0f);   // default
    const float cut  = reach(1.5f);
    check_near(kept, 209.5f, 1.0f, "a miter within the limit reaches its point");
    check_near(cut, 204.8f, 1.0f, "and past the limit is cut back to the bevel");
}

DIL_TEST(Path, stroke_a_closed_path)
{
    // A closed triangle has no ends: three joins and nothing else.
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(100.0f, 30.0f));
    p.line_to(dil::Vec2(170.0f, 150.0f));
    p.line_to(dil::Vec2(30.0f, 150.0f));
    p.close();

    dil::StrokeStyle s;
    s.width = 6.0f;
    dil::stroke_path(dl, p, kWhite, s);

    const std::vector<Tri> ts = triangles(dl);
    EXPECT2(covered(dil::Vec2(100.0f, 150.0f), ts), "the closing edge is stroked");
    EXPECT2(!covered(dil::Vec2(100.0f, 100.0f), ts), "and the inside is not filled");

    const float side = sqrtf(70.0f * 70.0f + 120.0f * 120.0f);
    const float len  = 2.0f * side + 140.0f;
    check_near(opaque_area(ts), len * 5.0f, len * 0.12f, "a closed stroke covers its perimeter");
}

DIL_TEST(Path, stroke_a_hairline)
{
    // Thinner than a pixel is drawn a pixel wide and faded, rather than as a
    // sliver that lands between two pixels and disappears.
    dil::DrawList dl = make_list();
    dil::Path p;
    p.set_tolerance(0.25f);
    p.move_to(dil::Vec2(20.0f, 50.0f));
    p.line_to(dil::Vec2(120.0f, 50.0f));

    dil::StrokeStyle s;
    s.width = 0.25f;
    dil::stroke_path(dl, p, kWhite, s);

    int most = 0;
    for (const auto& v : dl.vertices())
    {
        const int a = (int)(v.col >> 24);
        most = a > most ? a : most;
    }
    EXPECT2(most > 0 && most < 120, "a hairline is faded rather than thinned away");
}

DIL_TEST(Path, nothing_to_draw)
{
    dil::DrawList dl = make_list();
    dil::Path p;
    dil::fill_path(dl, p, kWhite, dil::FillRule::OddEven);
    dil::StrokeStyle s;
    dil::stroke_path(dl, p, kWhite, s);
    VERIFY2(dl.vertex_count() == 0, "an empty path draws nothing");

    dil::Path two;
    two.move_to(dil::Vec2(10.0f, 10.0f));
    two.line_to(dil::Vec2(90.0f, 10.0f));
    dil::fill_path(dl, two, kWhite, dil::FillRule::OddEven);
    VERIFY2(dl.vertex_count() == 0, "and a path of two points has no area to fill");

    dil::fill_path(dl, two, 0x00FFFFFFu, dil::FillRule::OddEven);
    EXPECT2(dl.vertex_count() == 0, "a transparent colour draws nothing");
}

// Context2D's text() and strokeText() put the baseline where they are told:
// with `on_baseline` the glyphs' ink sits on that line whatever letters they
// are. The PathText placement (the top of the ink at y) moved it with the
// letters -- "ace" drew 13.6 px higher than "Abc" at 40 px (review 2026-10-25).
DIL_TEST(Path, text_outline_on_baseline)
{
    dil::font::Face* f = dil::font::load_file("C:/Windows/Fonts/arial.ttf");
    if (!f)
        SKIP("no C:/Windows/Fonts/arial.ttf");
    dil::font::set_default(f, 16.0f);
    for (const char* s : { "ace", "Abc" })
    {
        dil::Path p;
        dil::add_text_outline(p, "", 40.0f, 400, false, s, dil::Vec2(10.0f, 60.0f), true);
        dil::Vec2 lo, hi;
        p.bounds(lo, hi);
        // Round letters overshoot the baseline by a fraction of a pixel.
        check_near(hi.y, 60.0f, 1.0f, (std::string("the bottom of \"") + s + "\"'s ink").c_str());
    }
    // Without it, PathText's: the top of the ink at y.
    dil::Path q;
    dil::add_text_outline(q, "", 40.0f, 400, false, "ace", dil::Vec2(10.0f, 60.0f));
    dil::Vec2 lo, hi;
    q.bounds(lo, hi);
    check_near(lo.y, 60.0f, 0.01f, "PathText's top of the ink");
}

} // namespace
