// Checks v7 stage 5's path geometry: flattening, the SVG subset, the stroker
// and the tessellator.
//
//   tests\runtime-visuals\path-test.ps1
//
// Nothing is drawn: the draw list is filled on the CPU and its triangles are
// read back. Two things are asked of them.
//
//   * Coverage. A filled shape is rasterised by hand from the triangles -- the
//     winding of every one is counted at a point, and a point inside an odd
//     number of them is covered -- and compared with the answer worked out from
//     the shape's own definition. That is what says a concave fill, a hole and
//     the two fill rules came out right, rather than merely came out.
//   * Area. A stroke of width w along a path of length L covers about w*L, and
//     the area of the triangles is a number that can be compared with it.
//
// Both are measured on the opaque part: the anti-aliased fringe is half a pixel
// of gradient either side of the true outline, and a test that counted it would
// be testing the fringe rather than the shape.
#include "dil/render/dil_path.h"

#include <math.h>
#include <stdio.h>

#include <vector>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const char* what, const char* detail = nullptr)
{
    ++checks;
    if (ok)
        return;
    ++failures;
    printf("FAIL %s%s%s\n", what, detail ? ": " : "", detail ? detail : "");
}

void check_near(float got, float want, float tol, const char* what)
{
    ++checks;
    if (fabsf(got - want) <= tol)
        return;
    ++failures;
    printf("FAIL %s: got %.3f, want %.3f +/- %.3f\n", what, (double)got, (double)want,
           (double)tol);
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
// disagree. Points within `skip` of an edge are not counted: that is where the
// fringe is, and the two answers are allowed to differ inside it.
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

} // namespace

//-----------------------------------------------------------------------------

int main()
{
    // ---- flattening --------------------------------------------------------
    {
        dil::Path p;
        p.set_tolerance(0.25f);
        p.move_to(dil::Vec2(0.0f, 0.0f));
        p.line_to(dil::Vec2(100.0f, 0.0f));
        check(p.contour_count() == 1, "a line is one contour");
        check(p.contour_size(0) == 2, "and two points");

        p.move_to(dil::Vec2(0.0f, 50.0f));
        check(p.contour_count() == 2, "move_to starts another contour");

        // A point on top of the last one is not a segment.
        p.line_to(dil::Vec2(0.0f, 50.0f));
        check(p.contour_size(1) == 1, "a repeated point is dropped");
    }

    {
        // A half-circle drawn as an arc: every point on it is the radius from
        // the centre, and the tolerance says how far off that it may be.
        dil::Path p;
        p.set_tolerance(0.25f);
        p.arc_centre(dil::Vec2(0.0f, 0.0f), 100.0f, 0.0f, 180.0f);

        float worst = 0.0f;
        const dil::Vec2* pts = p.contour(0);
        const int n = p.contour_size(0);
        for (int i = 0; i + 1 < n; ++i)
        {
            // The midpoint of a chord is where a flattened arc strays furthest.
            const dil::Vec2 m((pts[i].x + pts[i + 1].x) * 0.5f,
                              (pts[i].y + pts[i + 1].y) * 0.5f);
            const float d = fabsf(sqrtf(m.x * m.x + m.y * m.y) - 100.0f);
            worst = d > worst ? d : worst;
        }
        printf("     arc r=100: %d points, worst deviation %.4f px\n", n, (double)worst);
        check(worst <= 0.25f, "an arc is flattened to within its tolerance");
        check(n < 60, "and does not use more points than it needs");
    }

    {
        // A cubic that is really a straight line needs no subdivision at all.
        dil::Path p;
        p.set_tolerance(0.25f);
        p.move_to(dil::Vec2(0.0f, 0.0f));
        p.cubic_to(dil::Vec2(30.0f, 0.0f), dil::Vec2(60.0f, 0.0f), dil::Vec2(90.0f, 0.0f));
        check(p.contour_size(0) == 2, "a straight cubic is one segment");
    }

    // ---- the SVG subset ----------------------------------------------------
    {
        dil::Path p;
        p.set_tolerance(0.25f);
        std::string err;
        const bool ok = dil::parse_svg_path("M 10 10 L 90 10 L 90 90 Z", p, &err);
        check(ok, "a simple path parses", err.c_str());
        check(p.contour_count() == 1, "into one contour");
        check(p.contour_size(0) == 3, "of three points");
        check(p.contour_closed(0), "closed by Z");
    }

    {
        // Relative commands, a shorthand cubic, and flags written without
        // separators -- all three things an SVG string does that a naive
        // reader gets wrong.
        dil::Path p;
        p.set_tolerance(0.25f);
        std::string err;
        const bool ok = dil::parse_svg_path("m10 10 h80 v80 h-80 z", p, &err);
        check(ok, "relative commands parse", err.c_str());
        check(p.contour_size(0) == 4, "h and v each add a point");
        if (p.contour_size(0) == 4)
        {
            const dil::Vec2* q = p.contour(0);
            check_near(q[2].x, 90.0f, 0.001f, "h then v lands right");
            check_near(q[2].y, 90.0f, 0.001f, "h then v lands down");
        }
    }

    {
        dil::Path p;
        p.set_tolerance(0.25f);
        std::string err;
        // A quarter circle as an arc, its flags run together, as SVG allows.
        const bool ok = dil::parse_svg_path("M0 100a100 100 0 0150 -87", p, &err);
        check(ok, "an arc with run-together flags parses", err.c_str());
        if (ok && p.contour_count() == 1)
        {
            const int n = p.contour_size(0);
            const dil::Vec2* q = p.contour(0);
            check_near(q[n - 1].x, 50.0f, 0.01f, "an arc ends where it was told (x)");
            check_near(q[n - 1].y, 13.0f, 0.01f, "an arc ends where it was told (y)");
        }
    }

    {
        dil::Path p;
        std::string err;
        check(!dil::parse_svg_path("L 10 10", p, &err), "a path must start with a command");
        check(!err.empty(), "and says why");

        dil::Path p2;
        std::string err2;
        check(!dil::parse_svg_path("M 10", p2, &err2), "M with one number is refused");
    }

    // ---- filling: a convex shape -------------------------------------------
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
        const float area = opaque_area(ts);
        // The opaque part stops half a pixel inside the outline.
        printf("     100x70 rect: %d triangles, opaque area %.1f (want %.1f)\n",
               (int)ts.size(), (double)area, (double)(99.0f * 69.0f));
        check_near(area, 99.0f * 69.0f, 40.0f, "a rectangle's fill covers its area");
    }

    // ---- filling: concave --------------------------------------------------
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
        printf("     concave L: %d points tested, %d wrong\n", d.tested, d.wrong);
        check(d.tested > 4000, "the L was swept properly");
        check(d.wrong == 0, "a concave fill covers exactly the shape");
    }

    // ---- filling: a hole ---------------------------------------------------
    {
        // A square with a square hole, the hole wound the other way.
        const dil::Vec2 outer[] = {
            { 20.0f, 20.0f }, { 120.0f, 20.0f }, { 120.0f, 120.0f }, { 20.0f, 120.0f },
        };
        const dil::Vec2 innerp[] = {
            { 50.0f, 50.0f }, { 50.0f, 90.0f }, { 90.0f, 90.0f }, { 90.0f, 50.0f },
        };

        for (int rule = 0; rule < 2; ++rule)
        {
            dil::DrawList dl = make_list();
            dil::Path p;
            p.set_tolerance(0.25f);
            p.move_to(outer[0]);
            for (int i = 1; i < 4; ++i) p.line_to(outer[i]);
            p.close();
            p.move_to(innerp[0]);
            for (int i = 1; i < 4; ++i) p.line_to(innerp[i]);
            p.close();
            dil::fill_path(dl, p, kWhite,
                           rule ? dil::FillRule::Winding : dil::FillRule::OddEven);

            const std::vector<Tri> ts = triangles(dl);
            const Disagreement d = sweep(
                ts, dil::Vec2(10.0f, 10.0f), dil::Vec2(130.0f, 130.0f), 1.0f,
                [&](dil::Vec2 q) {
                    return poly_has(outer, 4, q) && !poly_has(innerp, 4, q);
                },
                [&](dil::Vec2 q) {
                    const float m = 2.0f;
                    const bool near_out = fabsf(q.x - 20.0f) < m || fabsf(q.x - 120.0f) < m ||
                                          fabsf(q.y - 20.0f) < m || fabsf(q.y - 120.0f) < m;
                    const bool near_in  = fabsf(q.x - 50.0f) < m || fabsf(q.x - 90.0f) < m ||
                                          fabsf(q.y - 50.0f) < m || fabsf(q.y - 90.0f) < m;
                    // Only near the hole's edge where the hole actually is.
                    return near_out ||
                           (near_in && q.x > 46.0f && q.x < 94.0f &&
                            q.y > 46.0f && q.y < 94.0f);
                });
            printf("     hole (%s): %d tested, %d wrong\n",
                   rule ? "winding" : "odd-even", d.tested, d.wrong);
            check(d.wrong == 0, rule ? "a hole is left out under the winding rule"
                                     : "a hole is left out under the odd-even rule");
        }
    }

    // ---- filling: two separate shapes in one path --------------------------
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
        check(covered(dil::Vec2(40.0f, 40.0f), ts), "the first square is filled");
        check(covered(dil::Vec2(120.0f, 40.0f), ts), "and so is the second");
        check(!covered(dil::Vec2(80.0f, 40.0f), ts), "and the gap between them is not");
        check_near(opaque_area(ts), 2.0f * 39.0f * 39.0f, 60.0f, "both squares' worth of area");
    }

    // ---- stroking ----------------------------------------------------------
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
        // The opaque core is a pixel narrower than the stroke: half a pixel of
        // fringe either side.
        check_near(opaque_area(ts), 200.0f * 7.0f, 6.0f, "a straight stroke covers w by L");
        check(covered(dil::Vec2(120.0f, 50.0f), ts), "its middle is painted");
        check(!covered(dil::Vec2(120.0f, 60.0f), ts), "and outside it is not");
        check(!covered(dil::Vec2(10.0f, 50.0f), ts), "a flat cap does not overshoot");
    }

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
        check(covered(dil::Vec2(18.0f, 50.0f), ts), "a square cap reaches past the end");
        check(!covered(dil::Vec2(25.0f, 50.0f), ts) == false, "and the line itself is painted");
        check_near(opaque_area(ts), 208.0f * 7.0f, 8.0f, "and adds a width of area");
    }

    {
        // A round cap is a half-disc: it reaches past the end, and its corners
        // do not.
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
        check(covered(dil::Vec2(44.0f, 50.0f), ts), "a round cap reaches past the end");
        check(!covered(dil::Vec2(42.0f, 41.0f), ts), "but not into the corner");
        // A rectangle plus two half-discs, all a pixel in.
        const float want = 150.0f * 19.0f + 3.14159265f * 9.5f * 9.5f;
        check_near(opaque_area(ts), want, want * 0.03f, "and adds a disc of area");
    }

    {
        // A right angle. A miter join fills the corner out to the point; a
        // bevel cuts it off, so the bevel covers less.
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
        check(covered(dil::Vec2(158.0f, 42.0f), miter), "a miter fills its corner");
        check(!covered(dil::Vec2(158.0f, 42.0f), bevel), "a bevel cuts the corner off");

        const float am = opaque_area(miter), ab = opaque_area(bevel),
                    ar = opaque_area(round);
        printf("     corner areas: miter %.1f, round %.1f, bevel %.1f\n",
               (double)am, (double)ar, (double)ab);
        check(am > ar && ar > ab, "and a round join falls between the two");

        // On a right angle the miter point is one rail half-width out along
        // each normal, so what it adds beyond the bevel chord is the triangle
        // with those two as its legs.
        check_near(am - ab, 0.5f * 9.5f * 9.5f, 3.0f,
                   "the miter's extra area is the corner triangle");
    }

    {
        // A miter past the limit falls back to a bevel rather than reaching to
        // a point several widths beyond the corner.
        //
        // The turn is 120 degrees, where the miter reaches 1/cos(60) = 2 rail
        // half-widths out: a limit of 4 keeps it and one of 1.5 cuts it. How
        // far the corner reaches is the rightmost vertex, since the corner is
        // the rightmost thing in the path.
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

        const float kept = reach(4.0f);     // default
        const float cut  = reach(1.5f);
        printf("     miter at 120 deg: kept reaches %.1f, limited reaches %.1f\n",
               (double)kept, (double)cut);
        check_near(kept, 209.5f, 1.0f, "a miter within the limit reaches its point");
        check_near(cut, 204.8f, 1.0f, "and past the limit is cut back to the bevel");
    }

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
        check(covered(dil::Vec2(100.0f, 150.0f), ts), "the closing edge is stroked");
        check(!covered(dil::Vec2(100.0f, 100.0f), ts), "and the inside is not filled");

        const float side = sqrtf(70.0f * 70.0f + 120.0f * 120.0f);
        const float len  = 2.0f * side + 140.0f;
        check_near(opaque_area(ts), len * 5.0f, len * 0.12f,
                   "a closed stroke covers its perimeter");
    }

    {
        // Thinner than a pixel is drawn a pixel wide and faded, rather than as
        // a sliver that lands between two pixels and disappears.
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
        printf("     hairline 0.25 px: strongest alpha %d of 255\n", most);
        check(most > 0 && most < 120, "a hairline is faded rather than thinned away");
    }

    // ---- nothing to draw ---------------------------------------------------
    {
        dil::DrawList dl = make_list();
        dil::Path p;
        dil::fill_path(dl, p, kWhite, dil::FillRule::OddEven);
        dil::StrokeStyle s;
        dil::stroke_path(dl, p, kWhite, s);
        check(dl.vertex_count() == 0, "an empty path draws nothing");

        dil::Path two;
        two.move_to(dil::Vec2(10.0f, 10.0f));
        two.line_to(dil::Vec2(90.0f, 10.0f));
        dil::fill_path(dl, two, kWhite, dil::FillRule::OddEven);
        check(dl.vertex_count() == 0, "and a path of two points has no area to fill");

        dil::fill_path(dl, two, 0x00FFFFFFu, dil::FillRule::OddEven);
        check(dl.vertex_count() == 0, "a transparent colour draws nothing");
    }

    printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
