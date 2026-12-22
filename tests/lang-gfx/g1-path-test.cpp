// checks the CPU path features -- crossing fills, dashes, the fill
// hit test, exact miter limits and the text outline builder's absence of
// crashes -- the same way tests/runtime-visuals/path-test.cpp checks the stroker and
// the tessellator: nothing is drawn, the draw list's triangles are read back.
//
//   tests\lang-gfx\g1-path-test.ps1
#include "dil/render/dil_path.h"

#include <chrono>
#include <math.h>
#include <stdio.h>

#include <vector>

using dil::Vec2;

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const char* what)
{
    ++checks;
    if (ok)
        return;
    ++failures;
    printf("FAIL %s\n", what);
}

struct Tri
{
    Vec2    a, b, c;
    uint8_t aa, ab, ac;
};

std::vector<Tri> triangles(const dil::DrawList& dl)
{
    std::vector<Tri> out;
    const auto& v = dl.vertices();
    const auto& i = dl.indices();
    for (size_t k = 0; k + 2 < i.size(); k += 3)
    {
        Tri t;
        t.a  = v[i[k]].pos;
        t.b  = v[i[k + 1]].pos;
        t.c  = v[i[k + 2]].pos;
        t.aa = (uint8_t)(v[i[k]].col >> 24);
        t.ab = (uint8_t)(v[i[k + 1]].col >> 24);
        t.ac = (uint8_t)(v[i[k + 2]].col >> 24);
        out.push_back(t);
    }
    return out;
}

bool in_tri(Vec2 p, const Tri& t)
{
    auto side = [](Vec2 a, Vec2 b, Vec2 q) {
        return (b.x - a.x) * (q.y - a.y) - (q.x - a.x) * (b.y - a.y);
    };
    // A triangle of no area covers nothing: all three sides read 0 for every
    // point, which passed for "inside" (a stroke's standing inner corner is
    // such a triangle, and hid whatever was not painted).
    if (side(t.a, t.b, t.c) == 0.0f)
        return false;
    const float d0 = side(t.a, t.b, p), d1 = side(t.b, t.c, p), d2 = side(t.c, t.a, p);
    const bool neg = d0 < 0.0f || d1 < 0.0f || d2 < 0.0f;
    const bool pos = d0 > 0.0f || d1 > 0.0f || d2 > 0.0f;
    return !(neg && pos);
}

// How many opaque triangles cover the point: 0 is not painted, 1 is painted
// once, and more is painted twice over -- a fill that overlaps itself, which
// a half-transparent colour would show.
int cover_count(Vec2 p, const std::vector<Tri>& ts)
{
    int n = 0;
    for (const Tri& t : ts)
        if (t.aa == 255 && t.ab == 255 && t.ac == 255 && in_tri(p, t))
            ++n;
    return n;
}

dil::DrawList make_list()
{
    dil::DrawList dl;
    dil::ClipRect all{ -10000.0f, -10000.0f, 10000.0f, 10000.0f };
    dl.begin(all);
    return dl;
}

float seg_dist(Vec2 q, Vec2 a, Vec2 b)
{
    const Vec2  d(b.x - a.x, b.y - a.y);
    const float L2 = d.x * d.x + d.y * d.y;
    float t = L2 > 0.0f ? ((q.x - a.x) * d.x + (q.y - a.y) * d.y) / L2 : 0.0f;
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    const float dx = q.x - (a.x + d.x * t), dy = q.y - (a.y + d.y * t);
    return sqrtf(dx * dx + dy * dy);
}

float path_dist(const dil::Path& p, Vec2 q)
{
    float best = 1e30f;
    for (int ci = 0; ci < p.contour_count(); ++ci)
    {
        const Vec2* pts = p.contour(ci);
        const int   n   = p.contour_size(ci);
        for (int i = 0; i < n; ++i)
        {
            const float d = seg_dist(q, pts[i], pts[(i + 1) % n]);
            best = d < best ? d : best;
        }
    }
    return best;
}

// Fills `p` the way a Shape does -- split first when its contours cross -- and
// compares coverage on a grid with path_fill_contains(), the reference.
void check_fill(const char* name, const dil::Path& p, dil::FillRule rule, Vec2 lo, Vec2 hi)
{
    dil::DrawList dl = make_list();
    dil::Path     split;
    if (dil::split_crossings(p, rule, split))
        dil::fill_path(dl, split, 0xFFFFFFFFu, dil::FillRule::OddEven);
    else
        dil::fill_path(dl, p, 0xFFFFFFFFu, rule);
    const std::vector<Tri> ts = triangles(dl);

    int tested = 0, wrong = 0, twice = 0;
    for (float y = lo.y; y <= hi.y; y += 1.0f)
        for (float x = lo.x; x <= hi.x; x += 1.0f)
        {
            const Vec2 q(x + 0.37f, y + 0.41f);
            if (path_dist(p, q) < 1.5f)
                continue;
            ++tested;
            const bool want = dil::path_fill_contains(p, q, rule);
            const int  got  = cover_count(q, ts);
            if ((got > 0) != want)
                ++wrong;
            if (got > 1)
                ++twice;
        }
    char buf[200];
    snprintf(buf, sizeof(buf), "%s: %d of %d grid points wrong", name, wrong, tested);
    check(wrong == 0, buf);
    snprintf(buf, sizeof(buf), "%s: %d grid points painted twice", name, twice);
    check(twice == 0, buf);
    printf("  %-28s %5d points, %d wrong, %d twice\n", name, tested, wrong, twice);
}

dil::Path star(Vec2 c, float r)
{
    dil::Path p;
    const float k = 3.14159265f / 180.0f;
    for (int i = 0; i < 5; ++i)
    {
        const float a = (-90.0f + 144.0f * (float)i) * k;
        const Vec2  q(c.x + cosf(a) * r, c.y + sinf(a) * r);
        if (i == 0)
            p.move_to(q);
        else
            p.line_to(q);
    }
    p.close();
    return p;
}

//-----------------------------------------------------------------------------

void test_crossing_fills()
{
    printf("crossing fills\n");
    const dil::Path s = star(Vec2(100, 100), 80);
    check_fill("pentagram odd-even", s, dil::FillRule::OddEven, Vec2(10, 10), Vec2(190, 190));
    check_fill("pentagram winding", s, dil::FillRule::Winding, Vec2(10, 10), Vec2(190, 190));

    dil::Path eight;
    eight.move_to(Vec2(20, 20));
    eight.line_to(Vec2(120, 120));
    eight.line_to(Vec2(120, 20));
    eight.line_to(Vec2(20, 120));
    eight.close();
    check_fill("bow tie", eight, dil::FillRule::OddEven, Vec2(10, 10), Vec2(130, 130));

    // Two overlapping circles, same direction: winding fills the union,
    // odd-even leaves the lens empty.
    dil::Path two;
    two.arc_centre(Vec2(80, 80), 50, 0, 360);
    two.close();
    two.move_to(Vec2(170, 80));
    two.arc_centre(Vec2(130, 80), 40, 0, 360);
    two.close();
    check_fill("two circles winding", two, dil::FillRule::Winding, Vec2(20, 20), Vec2(180, 140));
    check_fill("two circles odd-even", two, dil::FillRule::OddEven, Vec2(20, 20), Vec2(180, 140));

    // A side of many points on one vertical line, crossed by a bar: the
    // splitter's merge of coincident points filed them by x alone, so the
    // whole side was compared point by point (review 2026-11-08).
    dil::Path comb;
    comb.move_to(Vec2(20, 20));
    comb.line_to(Vec2(120, 20));
    comb.line_to(Vec2(120, 120));
    comb.line_to(Vec2(20, 120));
    for (int i = 1; i < 400; ++i)
        comb.line_to(Vec2(20, 120 - (float)i * 0.25f));
    comb.close();
    comb.move_to(Vec2(5, 60));
    comb.line_to(Vec2(140, 60));
    comb.line_to(Vec2(140, 80));
    comb.line_to(Vec2(5, 80));
    comb.close();
    check_fill("comb and bar winding", comb, dil::FillRule::Winding, Vec2(0, 10), Vec2(150, 130));
    check_fill("comb and bar odd-even", comb, dil::FillRule::OddEven, Vec2(0, 10), Vec2(150, 130));

    // A path that does not cross: split_crossings says so and leaves it.
    dil::Path sq;
    sq.move_to(Vec2(0, 0));
    sq.line_to(Vec2(10, 0));
    sq.line_to(Vec2(10, 10));
    sq.line_to(Vec2(0, 10));
    sq.close();
    dil::Path out;
    check(!dil::split_crossings(sq, dil::FillRule::OddEven, out), "a square does not cross");
}

void test_dashes()
{
    printf("dashes\n");
    dil::Path line;
    line.move_to(Vec2(0, 0));
    line.line_to(Vec2(100, 0));

    dil::Path d;
    const float pat[] = { 10, 5 };
    dil::dash_path(line, pat, 2, 0, d);
    // 0-10, 15-25, ... 90-100: seven dashes.
    check(d.contour_count() == 7, "10/5 over 100 gives 7 dashes");
    if (d.contour_count() == 7)
    {
        check(fabsf(d.contour(1)[0].x - 15.0f) < 1e-3f, "second dash starts at 15");
        check(fabsf(d.contour(6)[d.contour_size(6) - 1].x - 100.0f) < 1e-3f, "last dash ends at 100");
    }

    // An offset of 12 starts inside the first gap: the first dash is at 3.
    dil::dash_path(line, pat, 2, 12, d);
    check(d.contour_count() > 0 && fabsf(d.contour(0)[0].x - 3.0f) < 1e-3f, "offset 12 starts at 3");

    // A negative offset wraps: -3 is 12 into the 15-long period, 2 into the
    // gap, so the first dash starts at 3.
    dil::dash_path(line, pat, 2, -3, d);
    check(d.contour_count() > 0 && fabsf(d.contour(0)[0].x - 3.0f) < 1e-3f,
          "offset -3 starts at 3");

    // Zero-length dashes become dots.
    const float dots[] = { 0, 10 };
    dil::dash_path(line, dots, 2, 0, d);
    check(d.contour_count() == 11, "0/10 over 100 gives 11 dots");
    bool all_tiny = true;
    for (int i = 0; i < d.contour_count(); ++i)
    {
        const Vec2* q = d.contour(i);
        if (d.contour_size(i) != 2 || fabsf(q[1].x - q[0].x) > 0.01f)
            all_tiny = false;
    }
    check(all_tiny, "each dot is a two-point contour a hair long");

    // An odd pattern repeats twice: {10} is 10 on, 10 off.
    const float odd[] = { 10 };
    dil::dash_path(line, odd, 1, 0, d);
    check(d.contour_count() == 5, "{10} over 100 gives 5 dashes");

    // A closed square, perimeter 400, dashes 30/20 (period 50): the last dash
    // runs through the corner the square was closed at and joins the first.
    dil::Path sq;
    sq.move_to(Vec2(0, 0));
    sq.line_to(Vec2(100, 0));
    sq.line_to(Vec2(100, 100));
    sq.line_to(Vec2(0, 100));
    sq.close();
    const float p2[] = { 30, 20 };
    dil::dash_path(sq, p2, 2, 10, d);
    // Offset 10: on 0-20, off 20-40, on 40-70 ... The run at the end (390-400)
    // continues into 0-20, so 8 dashes, not 9.
    check(d.contour_count() == 8, "closed square joins its last dash to its first");

    // Corners: a dash over a corner keeps it.
    bool has_corner = false;
    for (int i = 0; i < d.contour_count(); ++i)
        for (int k = 0; k < d.contour_size(i); ++k)
            if (fabsf(d.contour(i)[k].x - 100.0f) < 1e-3f && fabsf(d.contour(i)[k].y) < 1e-3f)
                has_corner = true;
    check(has_corner, "a dash across the corner passes through it");

    // A stroke of the dashes draws something, and nothing NaN.
    dil::DrawList dl = make_list();
    dil::StrokeStyle st;
    st.width = 4;
    st.cap   = dil::Cap::Round;
    dil::dash_path(line, dots, 2, 0, d);
    dil::stroke_path(dl, d, 0xFFFFFFFFu, st);
    bool finite = !dl.vertices().empty();
    for (const auto& v : dl.vertices())
        if (!(v.pos.x == v.pos.x) || !(v.pos.y == v.pos.y))
            finite = false;
    check(finite, "round dots stroke to finite geometry");
}

void test_hits()
{
    printf("fill hit test\n");
    const dil::Path s = star(Vec2(100, 100), 80);
    check(dil::path_fill_contains(s, Vec2(100, 100), dil::FillRule::Winding), "star centre, winding");
    check(!dil::path_fill_contains(s, Vec2(100, 100), dil::FillRule::OddEven), "star centre, odd-even");
    check(dil::path_fill_contains(s, Vec2(100, 35), dil::FillRule::OddEven), "star tip");
    check(!dil::path_fill_contains(s, Vec2(5, 5), dil::FillRule::Winding), "outside the star");

    // A ring: two circles wound opposite ways.
    dil::Path ring;
    ring.arc_centre(Vec2(50, 50), 40, 0, 360);
    ring.close();
    ring.move_to(Vec2(70, 50));
    ring.arc_centre(Vec2(50, 50), 20, 360, 0);
    ring.close();
    check(dil::path_fill_contains(ring, Vec2(50, 20), dil::FillRule::Winding), "on the ring");
    check(!dil::path_fill_contains(ring, Vec2(50, 50), dil::FillRule::Winding), "in the ring's hole");
}

void test_miter()
{
    printf("miter limit\n");
    // A 20-degree V: its miter is 1/sin(10) = 5.76 half-widths long.
    auto tip_reach = [](float limit) {
        dil::Path p;
        const float k = 3.14159265f / 180.0f;
        p.move_to(Vec2(100 - cosf(10 * k) * 100, 100 - sinf(10 * k) * 100));
        p.line_to(Vec2(100, 100));
        p.line_to(Vec2(100 - cosf(10 * k) * 100, 100 + sinf(10 * k) * 100));
        dil::DrawList dl = make_list();
        dil::StrokeStyle st;
        st.width       = 10;
        st.join        = dil::Join::Miter;
        st.miter_limit = limit;
        dil::stroke_path(dl, p, 0xFFFFFFFFu, st);
        float xmax = 0;
        for (const auto& v : dl.vertices())
            xmax = v.pos.x > xmax ? v.pos.x : xmax;
        return xmax - 100.0f;
    };
    const float bevel = tip_reach(4.0f), miter = tip_reach(8.0f);
    char buf[160];
    snprintf(buf, sizeof(buf), "limit 4 bevels (reach %.2f)", (double)bevel);
    check(bevel < 6.0f, buf);
    // 5.76 x the outer half-width (5 + half a pixel of fringe) = 31.7.
    snprintf(buf, sizeof(buf), "limit 8 miters to ~31.7 (reach %.2f)", (double)miter);
    check(miter > 30.5f && miter < 33.0f, buf);

    // A 5-degree V: 22.9 half-widths -- past the old cap of 10.
    auto sharp = [](float limit) {
        dil::Path p;
        const float k = 3.14159265f / 180.0f;
        p.move_to(Vec2(100 - cosf(2.5f * k) * 300, 100 - sinf(2.5f * k) * 300));
        p.line_to(Vec2(100, 100));
        p.line_to(Vec2(100 - cosf(2.5f * k) * 300, 100 + sinf(2.5f * k) * 300));
        dil::DrawList dl = make_list();
        dil::StrokeStyle st;
        st.width       = 2;
        st.join        = dil::Join::Miter;
        st.miter_limit = limit;
        dil::stroke_path(dl, p, 0xFFFFFFFFu, st);
        float xmax = 0;
        for (const auto& v : dl.vertices())
            xmax = v.pos.x > xmax ? v.pos.x : xmax;
        return xmax - 100.0f;
    };
    const float far = sharp(40.0f);
    snprintf(buf, sizeof(buf), "limit 40 honours a 22.9 miter (reach %.2f)", (double)far);
    check(far > 21.0f, buf);
}

} // namespace

// A fill whose outline crosses itself, or runs along itself, read back point
// by point: every point clear of the outline is under one opaque triangle
// where the rule fills and under none where it does not. The rule is asked of
// path_fill_contains(), which counts crossings and cuts nothing.
//
// Each of these was painted wrong (review 2026-11-11): the split's contours
// meet at the crossings, and ear clipping took an ear with a point of the same
// ring on its corner -- areas beside the shape painted, others twice; boxes
// side by side lost the stretch of outline they share from end to end; and a
// contour gone round twice was filled under the even-odd rule, which fills
// none of it.
void test_touching_fills()
{
    struct Case
    {
        const char*   name;
        dil::FillRule rule;
        int           starts[5];   // where each contour starts in pts, then -1
        float         pts[40];
        int           n;           // points
    };
    static const Case cases[] = {
        { "a star of eight crossing itself, even-odd", dil::FillRule::OddEven, { 0, -1 },
          { 75.7275f, 178.546f, 135.6117f, 38.5654f, 88.4632f, 8.1312f, 86.2497f, 72.7939f, 178.7702f, 114.0809f,
            88.8242f, 169.977f, 102.6581f, 132.186f, 137.0253f, 139.5751f }, 8 },
        { "nine points crossing many times, even-odd", dil::FillRule::OddEven, { 0, -1 },
          { 155.1836f, 56.585f, 173.397f, 194.4376f, 133.6775f, 122.8076f, 77.0689f, 173.3115f, 134.0176f, 87.9787f,
            78.1025f, 141.2813f, 159.7151f, 62.4921f, 10.9394f, 110.621f, 96.2437f, 101.1381f }, 9 },
        { "four boxes sharing sides, winding", dil::FillRule::Winding, { 0, 4, 8, 12, -1 },
          { 60, 60, 90, 60, 90, 110, 60, 110, 10, 40, 90, 40, 90, 140, 10, 140,
            50, 170, 120, 170, 120, 80, 50, 80, 30, 60, 120, 60, 120, 20, 30, 20 }, 16 },
        { "a square gone round twice, even-odd", dil::FillRule::OddEven, { 0, -1 },
          { 10, 10, 60, 10, 60, 60, 10, 60, 10, 10, 60, 10, 60, 60, 10, 60 }, 8 },
        { "a square gone round twice, winding", dil::FillRule::Winding, { 0, -1 },
          { 10, 10, 60, 10, 60, 60, 10, 60, 10, 10, 60, 10, 60, 60, 10, 60 }, 8 },
        // The path fuzzer of 2026-11-11 (random polygons against the winding
        // number). Nothing crosses in the first three: the half-pixel inset
        // ring crossed itself, or an ear was cut over an edge gone along twice.
        { "a corner half a pixel from an edge (the inset ring crosses itself)", dil::FillRule::OddEven, { 0, -1 },
          { 19.2682f, 168.8950f, 37.0468f, 64.3510f, 147.6370f, 16.5160f, 144.0622f, 117.8416f, 119.9836f, 141.7690f,
            68.8942f, 51.2362f }, 6 },
        { "a spike a pixel wide at its foot", dil::FillRule::Winding, { 0, -1 },
          { 81.5680f, 156.2806f, 132.8284f, 26.9650f, 81.1171f, 157.2801f, 55.3294f, 168.2074f, 87.0454f, 185.3398f }, 5 },
        { "an edge gone along and back", dil::FillRule::Winding, { 0, -1 },
          { 80, 20, 20, 40, 180, 120, 80, 80, 180, 120, 180, 80 }, 6 },
        // ...or turned inside out whole, crossing nothing.
        { "a sliver with a spike on it, no room in it anywhere", dil::FillRule::Winding, { 0, -1 },
          { 172.1062f, 150.7474f, 156.9448f, 183.6766f, 171.7909f, 151.3552f, 20.1736f, 167.7556f }, 4 },
        // A corner of one triangle two hundredths of a pixel past the other's
        // edge: pieces shorter than the step the splitter judged them by.
        { "a corner just through another contour's edge", dil::FillRule::Winding, { 0, 3, -1 },
          { 42.3172f, 165.1024f, 23.9698f, 179.9956f, 15.1480f, 42.4144f, 105.6034f, 60.1552f, 18.2044f, 90.3862f,
            148.1194f, 28.8640f }, 6 },
        // Inset edges that cross inside a band of the band fill.
        { "a spike thinner than a pixel, by bands", dil::FillRule::OddEven, { 0, -1 },
          { 10.4230f, 35.4862f, 145.5454f, 84.3652f, 31.7818f, 43.2730f, 16.0084f, 78.9436f }, 4 },
        { "two triangles, one with a thin corner in the other", dil::FillRule::Winding, { 0, 3, -1 },
          { 77.4604f, 143.5960f, 46.5400f, 176.4694f, 149.2804f, 122.5090f, 113.9626f, 73.9666f, 147.2716f, 178.6654f,
            114.6934f, 71.1874f }, 6 },
        // Touching without crossing, and a contour that is only a line.
        { "a contour through one point twice", dil::FillRule::OddEven, { 0, -1 },
          { 80, 40, 120, 60, 120, 100, 180, 180, 180, 140, 120, 100 }, 6 },
        { "a line there and back across a triangle", dil::FillRule::OddEven, { 0, 3, -1 },
          { 140, 20, 140, 180, 140, 100, 20, 40, 100, 160, 160, 80 }, 6 },
        { "three points in a line over a triangle, winding", dil::FillRule::Winding, { 0, 3, -1 },
          { 80, 60, 40, 160, 100, 180, 120, 160, 20, 60, 80, 120 }, 6 },
    };
    for (const Case& c : cases)
    {
        dil::Path p;
        for (int i = 0, k = 0; i < c.n; ++i)
        {
            const Vec2 q(c.pts[i * 2], c.pts[i * 2 + 1]);
            if (c.starts[k] == i)
            {
                if (i)
                    p.close();
                p.move_to(q);
                ++k;
            }
            else
                p.line_to(q);
        }
        p.close();

        dil::DrawList dl = make_list();
        dil::Path     cut;
        if (dil::split_crossings(p, c.rule, cut))
            dil::fill_path(dl, cut, 0xff000000u, dil::FillRule::OddEven);
        else
            dil::fill_path(dl, p, 0xff000000u, c.rule);
        const std::vector<Tri> ts = triangles(dl);

        int unpainted = 0, beside = 0, twice = 0, asked = 0;
        // Steps of their own each way, so no point lands on the edge two
        // triangles share (a box's diagonal), where it would count for both.
        for (float y = 1.17f; y < 200.0f; y += 2.47f)
            for (float x = 1.31f; x < 200.0f; x += 2.53f)
            {
                const Vec2 q(x, y);
                if (path_dist(p, q) < 1.5f)
                    continue;   // in the fringe
                ++asked;
                const bool want = dil::path_fill_contains(p, q, c.rule);
                const int  got  = cover_count(q, ts);
                unpainted += want && got == 0;
                beside    += !want && got > 0;
                twice     += want && got > 1;
            }
        if (unpainted || beside || twice)
            printf("  %s: %d not painted, %d painted beside it, %d painted twice, of %d points\n", c.name, unpainted,
                   beside, twice, asked);
        check(asked > 1000 && unpainted == 0 && beside == 0 && twice == 0, c.name);
    }
}

// How much of the colour a point gets: every triangle over it, each with the
// alpha its three corners give it there, one over another.
float coverage(Vec2 p, const std::vector<Tri>& ts)
{
    float clear = 1.0f;
    for (const Tri& t : ts)
    {
        const float d = (t.b.x - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (t.b.y - t.a.y);
        if (d == 0.0f || !in_tri(p, t))
            continue;
        const float wb = ((p.x - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (p.y - t.a.y)) / d;
        const float wc = ((t.b.x - t.a.x) * (p.y - t.a.y) - (p.x - t.a.x) * (t.b.y - t.a.y)) / d;
        const float a  = ((1.0f - wb - wc) * t.aa + wb * t.ab + wc * t.ac) / 255.0f;
        clear *= 1.0f - (a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a);
    }
    return 1.0f - clear;
}

// A fill's sharp corners. Where a shape comes to a point it is thinner than a
// pixel for a while, and what it should leave there is its width: a needle
// fading to its tip, a thin notch open all the way down. Both rings of the
// fringe were mitered along the bisector and capped, so the strip between
// them lay along the edges: the tip was a row of opaque dots with no soft
// edge, the fringe reached pixels past it, and a notch two pixels wide was
// blurred shut far above its end (found against the pixels,
// 2026-11-11e). Now the outer side of the turn is cut square and the inner
// one stands where the edges' offsets meet.
void test_sharp_fill_corners()
{
    // A needle: 6 wide at x 100, its point at 170,80. `t` px from the point
    // it is 6t/70 wide.
    {
        dil::Path p;
        p.move_to(Vec2(100.0f, 77.0f));
        p.line_to(Vec2(170.0f, 80.0f));
        p.line_to(Vec2(100.0f, 83.0f));
        p.close();
        dil::DrawList dl = make_list();
        dil::fill_path(dl, p, 0xff000000u, dil::FillRule::OddEven);
        const std::vector<Tri> ts = triangles(dl);

        bool fades = true;
        for (float t = 2.0f; t <= 10.0f; t += 1.0f)
        {
            const float got  = coverage(Vec2(170.0f - t, 80.0f), ts);
            const float want = 6.0f * t / 70.0f;
            if (got < want - 0.3f || got > want + 0.3f)
            {
                printf("  needle, %g px from its point: %.2f, its width is %.2f\n", (double)t, (double)got, (double)want);
                fades = false;
            }
        }
        check(fades, "a needle fades to its point with its width");
        check(coverage(Vec2(130.0f, 80.0f), ts) > 0.99f, "a needle is solid where it is wide");
        bool beyond = true;
        for (float x = 171.5f; x < 177.0f; x += 1.0f)
            beyond = beyond && coverage(Vec2(x, 80.0f), ts) < 0.1f;
        check(beyond, "nothing is painted past a needle's point");
    }

    // A box with a notch cut down into it: 4 wide at the top (y 30), its end
    // at 100,130. `t` px above the end it is 4t/100 wide.
    {
        static const float pts[] = { 30, 30, 98, 30, 100, 130, 102, 30, 170, 30, 170, 140, 30, 140 };
        dil::Path p;
        p.move_to(Vec2(pts[0], pts[1]));
        for (int i = 1; i < 7; ++i)
            p.line_to(Vec2(pts[i * 2], pts[i * 2 + 1]));
        p.close();
        dil::DrawList dl = make_list();
        dil::fill_path(dl, p, 0xff000000u, dil::FillRule::OddEven);
        const std::vector<Tri> ts = triangles(dl);

        check(coverage(Vec2(100.0f, 60.0f), ts) < 0.1f, "a notch is open where it is wide");
        bool opens = true;
        for (float t = 6.0f; t <= 22.0f; t += 4.0f)
        {
            const float got  = coverage(Vec2(100.0f, 130.0f - t), ts);
            const float want = 1.0f - 4.0f * t / 100.0f;
            if (got < want - 0.3f || got > want + 0.3f)
            {
                printf("  notch, %g px above its end: %.2f, the box covers %.2f there\n", (double)t, (double)got,
                       (double)want);
                opens = false;
            }
        }
        check(opens, "a notch closes towards its end with its width");
        check(coverage(Vec2(100.0f, 134.0f), ts) > 0.99f, "the box is solid below a notch's end");
        check(coverage(Vec2(60.0f, 80.0f), ts) > 0.99f && cover_count(Vec2(60.0f, 80.0f), ts) == 1,
              "the box beside a notch is painted once");
    }
}

// A place a path only moved to is no line: a round cap makes a dot of a line
// of no length (a lineTo to where the path already is, a contour closed on
// its one point), not of a move with nothing drawn from it. A ShapePath that
// ended in a PathMove left a dot there (found against the pixels,
// 2026-11-11e).
void test_lone_moves()
{
    dil::StrokeStyle st;
    st.width = 8.0f;
    st.cap   = dil::Cap::Round;
    const auto painted = [&](const dil::Path& p, Vec2 at) {
        dil::DrawList dl = make_list();
        dil::stroke_path(dl, p, 0xFFFFFFFFu, st);
        return cover_count(at, triangles(dl)) > 0;
    };
    {
        dil::Path p;
        p.move_to(Vec2(20.0f, 20.0f));
        p.line_to(Vec2(60.0f, 20.0f));
        p.move_to(Vec2(100.0f, 80.0f));
        check(painted(p, Vec2(40.0f, 20.0f)), "the line before a last move is stroked");
        check(!painted(p, Vec2(100.0f, 80.0f)), "a move with nothing after it is not a dot");
    }
    {
        dil::Path p;
        p.move_to(Vec2(100.0f, 80.0f));
        p.line_to(Vec2(100.0f, 80.0f));
        p.move_to(Vec2(20.0f, 20.0f));
        p.line_to(Vec2(60.0f, 20.0f));
        check(painted(p, Vec2(100.0f, 80.0f)), "a line of no length is a dot under a round cap");
        check(painted(p, Vec2(40.0f, 20.0f)), "and the contour after it is its own");
    }
    {
        dil::Path p;
        p.move_to(Vec2(100.0f, 80.0f));
        p.close();
        check(painted(p, Vec2(100.0f, 80.0f)), "a contour closed on its one point is a dot");
    }
}

// A wide stroke round a tight bend of a curve. The curve was cut into as few
// segments as kept its points a quarter pixel from it, which at the top of a
// narrow loop is a few meeting at 60 or 90 degrees, and those joints took the
// path's join: flats under a bevel, a point under a miter, where the stroke's
// edge is a smooth arc (found against the pixels, 2026-11-11e). Now a
// curve turns no more than half a radian a segment and such joints are round,
// so everything nearer the curve than half the width is painted.
// Where a quadratic turns hardest: the point nearest its control point's pull,
// t = the foot of the curve's vertex.
Vec2 u_top(Vec2 a, Vec2 c, Vec2 b)
{
    const Vec2  d0(c.x - a.x, c.y - a.y), dd(a.x - 2.0f * c.x + b.x, a.y - 2.0f * c.y + b.y);
    float       t = -(d0.x * dd.x + d0.y * dd.y) / (dd.x * dd.x + dd.y * dd.y);
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    const float u = 1.0f - t;
    return Vec2(u * u * a.x + 2.0f * u * t * c.x + t * t * b.x, u * u * a.y + 2.0f * u * t * c.y + t * t * b.y);
}

void test_wide_strokes_on_tight_curves()
{
    const Vec2 a(83.0f, 144.0f), c(118.0f, 60.0f), b(90.0f, 130.0f);
    // Twice: 12 wide, where cutting the curve finer is what does it, and 80
    // wide, where half a radian at a joint is still a flat 1.2 px deep and
    // the round joint is.
    for (int j = 0; j < 4; ++j)
    {
        const float half = j < 2 ? 6.0f : 40.0f;
        dil::Path p;
        p.move_to(a);
        p.quad_to(c, b);
        dil::StrokeStyle st;
        st.width = half * 2.0f;
        st.join  = j % 2 == 0 ? dil::Join::Bevel : dil::Join::Miter;
        dil::DrawList dl = make_list();
        dil::stroke_path(dl, p, 0xFFFFFFFFu, st);
        const std::vector<Tri> ts = triangles(dl);

        int bare = 0, past = 0, asked = 0;
        for (int i = 2; i < 99; ++i)
        {
            const float t = (float)i / 100.0f, u = 1.0f - t;
            const Vec2  q(u * u * a.x + 2.0f * u * t * c.x + t * t * b.x, u * u * a.y + 2.0f * u * t * c.y + t * t * b.y);
            Vec2        d(u * (c.x - a.x) + t * (b.x - c.x), u * (c.y - a.y) + t * (b.y - c.y));
            const float l = sqrtf(d.x * d.x + d.y * d.y);
            if (l < 0.001f)
                continue;
            d = Vec2(d.x / l, d.y / l);
            for (int side = -1; side <= 1; side += 2)
            {
                ++asked;
                // Half a width from the curve, less the fringe and the two
                // tolerances (the curve's and the round joint's): inside it.
                const float out = (half - 1.3f) * (float)side;
                bare += cover_count(Vec2(q.x - d.y * out, q.y + d.x * out), ts) == 0;
            }
        }
        // ...and nothing a pixel and a half beyond the bend's top, where a
        // miter's point stood.
        {
            const Vec2 top(u_top(a, c, b));
            for (float r = half + 1.5f; r < half + 6.0f; r += 1.0f)
                for (float ang = 0.0f; ang < 6.28f; ang += 0.2f)
                {
                    const Vec2 q(top.x + cosf(ang) * r, top.y + sinf(ang) * r);
                    float      nearest = 1.0e9f;
                    for (int i = 0; i <= 400; ++i)
                    {
                        const float t = (float)i / 400.0f, u = 1.0f - t;
                        const Vec2  on(u * u * a.x + 2.0f * u * t * c.x + t * t * b.x,
                                       u * u * a.y + 2.0f * u * t * c.y + t * t * b.y);
                        const float dd = sqrtf((on.x - q.x) * (on.x - q.x) + (on.y - q.y) * (on.y - q.y));
                        nearest = dd < nearest ? dd : nearest;
                    }
                    if (nearest > half + 1.5f)
                        past += cover_count(q, ts) > 0;
                }
        }
        if (bare || past)
            printf("  %s: %d of %d points inside the stroke not painted, %d painted beyond it\n",
                   j % 2 == 0 ? "bevel" : "miter", bare, asked, past);
        check(asked > 150 && bare == 0, j % 2 == 0 ? "a bevelled stroke is whole round a tight bend"
                                                   : "a mitered stroke is whole round a tight bend");
        check(past == 0, j % 2 == 0 ? "and a bevelled one has nothing beyond it"
                                    : "and a mitered one has no point on it");
    }
}

// A stroke covers everything nearer its line than half its width, whatever the
// line does (round joins and caps, so that is the whole of it). The path
// fuzzer of 2026-11-11: at a hairpin of a few degrees the inner side stood at
// corner_normal()'s capped point, short of where the two inner edges meet,
// and a sliver between the two segments was left unpainted; a line doubling
// back exactly had its round join turned the wrong way (over the stroke, not
// round the end) and the inner half of the longer segment narrowed to nothing.
void test_hairpin_strokes()
{
    struct Case
    {
        const char* name;
        float       width;
        bool        closed;
        float       pts[12];
        int         n;
    };
    static const Case cases[] = {
        { "a hairpin of six degrees", 7.012f, true, { 160, 100, 40, 180, 160, 80, 100, 120, 100, 20 }, 5 },
        { "a line doubling back, the round end", 8.0f, false, { 60, 100, 120, 40, 80, 80 }, 3 },
        { "a long line and a short way back along it", 17.71f, false, { 100, 180, 40, 100, 20, 160, 160, 20, 120, 60 }, 5 },
    };
    for (const Case& c : cases)
    {
        dil::Path p;
        p.move_to(Vec2(c.pts[0], c.pts[1]));
        for (int i = 1; i < c.n; ++i)
            p.line_to(Vec2(c.pts[i * 2], c.pts[i * 2 + 1]));
        if (c.closed)
            p.close();
        dil::StrokeStyle st;
        st.width = c.width;
        st.join  = dil::Join::Round;
        st.cap   = dil::Cap::Round;

        dil::DrawList dl = make_list();
        dil::stroke_path(dl, p, 0xff000000u, st);
        const std::vector<Tri> ts = triangles(dl);

        int unpainted = 0, beside = 0, asked = 0;
        for (float y = -18.83f; y < 220.0f; y += 2.47f)
            for (float x = -18.69f; x < 220.0f; x += 2.53f)
            {
                const Vec2 q(x, y);
                // The distance to the line as drawn: an open one has no
                // closing segment.
                float d = 1e30f;
                for (int i = 0; i + 1 < c.n + (c.closed ? 1 : 0); ++i)
                {
                    const int   j  = (i + 1) % c.n;
                    const float di = seg_dist(q, Vec2(c.pts[i * 2], c.pts[i * 2 + 1]), Vec2(c.pts[j * 2], c.pts[j * 2 + 1]));
                    d = di < d ? di : d;
                }
                ++asked;
                if (d < c.width * 0.5f - 1.25f)
                    unpainted += cover_count(q, ts) == 0;
                else if (d > c.width * 0.5f + 1.25f)
                    for (const Tri& t : ts)
                        if ((t.b.x - t.a.x) * (t.c.y - t.a.y) != (t.c.x - t.a.x) * (t.b.y - t.a.y) && in_tri(q, t))
                        {
                            ++beside;
                            break;
                        }
            }
        if (unpainted || beside)
            printf("  %s: %d not painted, %d painted beside it, of %d points\n", c.name, unpainted, beside, asked);
        check(asked > 1000 && unpainted == 0 && beside == 0, c.name);
    }
}

// How many opaque triangles a GPU draws at the pixel whose centre is (px + .5,
// py + .5): corners snapped to the 1/256 pixel grid a rasteriser works on,
// and a centre exactly on an edge belonging to the triangle only when the
// edge is a top or a left one. All in whole numbers, so an edge two
// triangles share gives the pixel to exactly one of them -- and an edge that
// one triangle has whole and its neighbours have in two halves does not.
int gpu_cover_count(int px, int py, const std::vector<Tri>& ts)
{
    auto snap = [](float v) { return (long long)floorf(v * 256.0f + 0.5f); };
    const long long qx = (long long)px * 256 + 128, qy = (long long)py * 256 + 128;
    int n = 0;
    for (const Tri& t : ts)
    {
        if (!(t.aa == 255 && t.ab == 255 && t.ac == 255))
            continue;
        long long x[3] = { snap(t.a.x), snap(t.b.x), snap(t.c.x) };
        long long y[3] = { snap(t.a.y), snap(t.b.y), snap(t.c.y) };
        long long area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
        if (area == 0)
            continue;
        if (area < 0)
        {
            // The same way round for every triangle (clockwise, y down).
            std::swap(x[1], x[2]);
            std::swap(y[1], y[2]);
        }
        bool in = true;
        for (int e = 0; e < 3 && in; ++e)
        {
            const long long ax = x[e], ay = y[e], bx = x[(e + 1) % 3], by = y[(e + 1) % 3];
            const long long w = (bx - ax) * (qy - ay) - (by - ay) * (qx - ax);
            // Clockwise with y down: a top edge runs to the right, a left one upward.
            const bool top_left = (by == ay && bx > ax) || by < ay;
            in = w > 0 || (w == 0 && top_left);
        }
        n += in;
    }
    return n;
}

// A round cap and the stroke it ends meet along one edge. The cap was a fan
// about the line's end point, so its flat side was two edges -- end point to
// each rail -- where the stroke's last quad has one, rail to rail; on the
// pixel grid the end point is not on that edge, and a pixel centre in the
// sliver between belonged to neither: a white dot in the cap of Fluent's
// ComboBox chevron at 200%, whose 45 degree ends put pixel centres exactly on
// that line (review 2026-11-15d, found by drawing each control turned 180 and
// comparing). Every pixel well inside a capped line is painted exactly once.
void test_round_caps_are_watertight()
{
    int holes = 0, twice = 0, asked = 0;
    const float widths[] = { 3.0f, 4.0f, 5.0f, 7.5f };
    for (float width : widths)
        for (int dir = 0; dir < 16; ++dir)
            for (int off = 0; off < 4; ++off)
            {
                // The eight compass directions and eight between, from points
                // on whole and half pixels: where centres fall on the seam.
                static const float dx[16] = { 10, 10, 0, -10, -10, -10, 0, 10, 10, 7, 3, -4, -9, -6, 2, 8 };
                static const float dy[16] = { 0, 10, 10, 10, 0, -10, -10, -10, 3, 9, -8, 10, -2, -7, 11, -5 };
                // Far down a long page as well as near its top: a float there
                // is 1/2000 of a pixel coarse, which is what moves a corner to
                // the next step of the grid.
                const float far_x = (off & 1) ? 140.0f : 0.0f, far_y = (dir & 1) ? 5571.0f : (dir & 2) ? 1803.0f : 0.0f;
                const Vec2 a(40.0f + far_x + (off & 1) * 0.5f, 40.0f + far_y + (off >> 1) * 0.5f);
                const Vec2 b(a.x + dx[dir], a.y + dy[dir]);
                dil::Path p;
                p.move_to(a);
                p.line_to(b);
                dil::StrokeStyle st;
                st.width = width;
                st.cap   = dil::Cap::Round;
                st.join  = dil::Join::Round;
                dil::DrawList dl = make_list();
                dil::stroke_path(dl, p, 0xff000000u, st);
                const std::vector<Tri> ts = triangles(dl);
                for (int y = (int)far_y + 20; y < (int)far_y + 70; ++y)
                    for (int x = (int)far_x + 20; x < (int)far_x + 70; ++x)
                    {
                        // Inside the opaque core, clear of the cap's chords.
                        if (seg_dist(Vec2((float)x + 0.5f, (float)y + 0.5f), a, b) > (width - 1.0f) * 0.5f - 0.3f)
                            continue;
                        const int n = gpu_cover_count(x, y, ts);
                        ++asked;
                        holes += n == 0;
                        twice += n > 1;
                    }
            }
    if (holes || twice)
        printf("  round caps: %d pixels not painted, %d painted twice, of %d\n", holes, twice, asked);
    check(asked > 5000 && holes == 0 && twice == 0, "a round cap meets its line with no pixel lost or doubled");

    // A dot -- two caps back to back -- is whole too.
    holes = twice = asked = 0;
    for (int off = 0; off < 4; ++off)
    {
        const Vec2 a(40.0f + (off & 1) * 0.5f, 40.0f + (off >> 1) * 0.5f);
        dil::Path p;
        p.move_to(a);
        p.close();
        dil::StrokeStyle st;
        st.width = 9.0f;
        st.cap   = dil::Cap::Round;
        dil::DrawList dl = make_list();
        dil::stroke_path(dl, p, 0xff000000u, st);
        const std::vector<Tri> ts = triangles(dl);
        for (int y = 30; y < 52; ++y)
            for (int x = 30; x < 52; ++x)
            {
                if (seg_dist(Vec2((float)x + 0.5f, (float)y + 0.5f), a, a) > 4.0f - 0.3f)
                    continue;
                const int n = gpu_cover_count(x, y, ts);
                ++asked;
                holes += n == 0;
                twice += n > 1;
            }
    }
    if (holes || twice)
        printf("  a dot: %d pixels not painted, %d painted twice, of %d\n", holes, twice, asked);
    check(asked > 100 && holes == 0 && twice == 0, "a round dot is painted once all over");
}

// stroke_overlaps(): whether a stroke may cover a pixel twice, which a Canvas
// asks before drawing a see-through line (it is then drawn opaque into a
// layer and laid down once; review 2026-11-11f). No for what is drawn most --
// a line, a box, a circle, a chart's zigzag -- so those cost no layer; yes
// for every way a line can lie on itself.
void test_stroke_overlaps()
{
    {
        dil::Path p;
        p.move_to(Vec2(10, 10));
        p.line_to(Vec2(150, 60));
        check(!dil::stroke_overlaps(p, 10.0f), "a line does not overlap itself");
    }
    {
        dil::Path p;
        p.move_to(Vec2(10, 10));
        p.line_to(Vec2(110, 10));
        p.line_to(Vec2(110, 70));
        p.line_to(Vec2(10, 70));
        p.close();
        check(!dil::stroke_overlaps(p, 6.0f), "a box does not overlap itself");
    }
    {
        dil::Path p;
        p.move_to(Vec2(140, 100));
        p.arc_centre(Vec2(100, 100), 40.0f, 0.0f, 360.0f);
        p.close();
        check(!dil::stroke_overlaps(p, 10.0f), "a circle does not overlap itself");
    }
    {
        dil::Path p;
        p.move_to(Vec2(10, 100));
        for (int i = 1; i <= 8; ++i)
            p.line_to(Vec2(10.0f + 40.0f * (float)i, i % 2 ? 60.0f : 100.0f));
        check(!dil::stroke_overlaps(p, 4.0f), "a chart's zigzag does not overlap itself");
    }
    {
        dil::Path p;
        p.move_to(Vec2(10, 50));
        p.line_to(Vec2(90, 50));
        p.line_to(Vec2(50, 90));
        p.line_to(Vec2(50, 10));
        check(dil::stroke_overlaps(p, 4.0f), "a line that crosses itself");
    }
    {
        dil::Path p;
        p.move_to(Vec2(10, 30));
        p.line_to(Vec2(90, 30));
        p.move_to(Vec2(30, 10));
        p.line_to(Vec2(30, 90));
        check(dil::stroke_overlaps(p, 2.0f), "two lines of one path that cross");
    }
    {
        dil::Path p;
        p.move_to(Vec2(10, 30));
        p.line_to(Vec2(90, 30));
        p.move_to(Vec2(10, 60));
        p.line_to(Vec2(90, 60));
        check(!dil::stroke_overlaps(p, 8.0f), "two lines apart");
        check(dil::stroke_overlaps(p, 40.0f), "two lines nearer than their width");
    }
    {
        dil::Path p;
        p.move_to(Vec2(10, 30));
        p.line_to(Vec2(90, 30));
        p.line_to(Vec2(10, 30));
        check(dil::stroke_overlaps(p, 4.0f), "a line there and back");
    }
    {
        dil::Path p;
        p.move_to(Vec2(10, 30));
        p.line_to(Vec2(60, 30));
        p.arc_centre(Vec2(60, 33), 3.0f, -90.0f, 90.0f);
        p.line_to(Vec2(10, 36));
        check(dil::stroke_overlaps(p, 20.0f), "a turn tighter than half the width");
    }
    {
        dil::Path p;
        p.move_to(Vec2(0, 50));
        p.line_to(Vec2(200, 50));
        p.move_to(Vec2(95, 50));
        p.line_to(Vec2(105, 50));
        check(dil::stroke_overlaps(p, 40.0f), "a line wholly inside another's width");
    }
}

// Review 2026-11-13d: a fill cut by bands (a shape with detail finer than a
// pixel, or one that touches itself) wrote one trapezoid for every span of
// every band -- a band for each height at which the shape has a point -- so
// the triangles went up with the square of the points: 212 000 for the star
// below, a quarter of a million for an area chart of 1000 samples, all of
// them laid down again every frame the shape is drawn. A span is now one
// trapezoid for as long as the same two edges bound it.
void test_fill_spans_are_not_cut_at_every_point()
{
    // A star of 2000 points, its spikes about half a pixel wide at their
    // roots: every inset ring folds, so it is filled by bands.
    const int n = 2000;
    dil::Path p;
    for (int i = 0; i < n; ++i)
    {
        const float r = i % 2 ? 150.0f : 190.0f, a = (float)i * 6.2831853f / (float)n;
        const Vec2  q(200.0f + r * cosf(a), 400.0f + r * sinf(a));
        if (i)
            p.line_to(q);
        else
            p.move_to(q);
    }
    p.close();
    dil::DrawList dl = make_list();
    dil::fill_path(dl, p, 0xff000000u, dil::FillRule::Winding);
    const std::vector<Tri> ts = triangles(dl);
    if (ts.size() > 30000)
        printf("  a star of %d points: %d triangles\n", n, (int)ts.size());
    check(ts.size() <= 30000, "a fill by bands takes triangles in proportion to its points");
    check(coverage(Vec2(200.0f, 400.0f), ts) > 0.99f, "the star is solid at its middle");
    check(coverage(Vec2(200.0f + 100.0f, 400.0f + 60.0f), ts) > 0.99f, "the star is solid inside its inner radius");
    check(coverage(Vec2(200.0f + 195.0f, 400.0f + 20.0f), ts) < 0.01f, "nothing is painted outside the star");

    // The same paint as cutting it at every point gave: an L of two boxes
    // that touch along a side, which goes by bands, holds its area exactly.
    dil::Path l;
    l.move_to(Vec2(10.0f, 10.0f));
    l.line_to(Vec2(60.0f, 10.0f));
    l.line_to(Vec2(60.0f, 110.0f));
    l.line_to(Vec2(10.0f, 110.0f));
    l.close();
    l.move_to(Vec2(60.0f, 60.0f));
    l.line_to(Vec2(160.0f, 60.0f));
    l.line_to(Vec2(160.0f, 110.0f));
    l.line_to(Vec2(60.0f, 110.0f));
    l.close();
    dil::Path cut;
    dil::split_crossings(l, dil::FillRule::Winding, cut);
    dil::DrawList dl2 = make_list();
    dil::fill_path(dl2, cut, 0xff000000u, dil::FillRule::OddEven);
    const std::vector<Tri> t2 = triangles(dl2);
    bool whole = true;
    for (float y = 15.0f; y < 108.0f; y += 9.0f)
        for (float x = 15.0f; x < 158.0f; x += 9.0f)
        {
            const bool in  = (x < 60.0f) || (y > 60.0f);
            const float c  = coverage(Vec2(x, y), t2);
            const bool edge = fabsf(x - 60.0f) < 2.0f || fabsf(y - 60.0f) < 2.0f;
            if (!edge && (in ? c < 0.99f || c > 1.01f : c > 0.01f))
            {
                printf("  the L at %g,%g: %.2f\n", (double)x, (double)y, (double)c);
                whole = false;
            }
        }
    check(whole, "two boxes that touch are painted once all over, and nowhere else");

    // Review 2026-11-13e: an area chart with more samples than pixels -- 2000
    // over 400 px, the curve jumping up and down by a hundred pixels. Its
    // inset ring crosses itself at every sample, and by bands each crossing
    // cut the band it is in right across: 241 000 triangles and 54 ms. Swept
    // (sweep_fill), the work and the triangles go with the points and the
    // crossings.
    dil::Path chart;
    unsigned  seed = 12345u;
    chart.move_to(Vec2(0.0f, 700.0f));
    for (int i = 0; i < 2000; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        chart.line_to(Vec2(400.0f * (float)i / 1999.0f,
                           300.0f + (float)(seed >> 20) / 4096.0f * 200.0f + 80.0f * sinf((float)i * 0.01f)));
    }
    chart.line_to(Vec2(400.0f, 700.0f));
    chart.close();
    dil::DrawList dl3 = make_list();
    dil::fill_path(dl3, chart, 0xff000000u, dil::FillRule::Winding);
    const std::vector<Tri> t3 = triangles(dl3);
    if (t3.size() > 40000)
        printf("  a chart of 2000 samples: %d triangles\n", (int)t3.size());
    check(t3.size() <= 40000, "a fill whose inset crosses itself all along takes triangles in proportion too");
    check(coverage(Vec2(200.3f, 650.2f), t3) > 0.99f && coverage(Vec2(37.1f, 690.4f), t3) > 0.99f,
          "the chart is solid under its curve");
    check(coverage(Vec2(200.3f, 205.2f), t3) < 0.01f && coverage(Vec2(410.3f, 500.2f), t3) < 0.01f,
          "nothing is painted over the curve or beside the chart");
    // Half way up the noise about half the width is under the curve.
    float under = 0.0f;
    for (int i = 0; i < 400; ++i)
    {
        const float c = coverage(Vec2((float)i + 0.37f, 440.3f), t3);
        under += c > 1.0f ? 1.0f : c;
    }
    if (under < 120.0f || under > 330.0f)
        printf("  the chart, half way up: %.1f of 400 px under the curve\n", (double)under);
    check(under >= 120.0f && under <= 330.0f, "the chart is filled where its samples are over the line, and only there");

    // Review 2026-11-13f: 16 000 samples over the same 400 px, forty to a
    // pixel. Its inset ring crosses itself over a million times, and a
    // quarter of those crossings are at a height -- a float -- at which
    // something else happens somewhere else along the row. Each such height
    // was seen to as one stretch from the first place to the last, hundreds
    // of edges put in order again every time: 5 s. Each place is seen to by
    // itself now (a tenth of a second here).
    dil::Path dense;
    seed = 12345u;
    dense.move_to(Vec2(0.0f, 700.0f));
    for (int i = 0; i < 16000; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        dense.line_to(Vec2(400.0f * (float)i / 15999.0f,
                           300.0f + (float)(seed >> 20) / 4096.0f * 200.0f + 80.0f * sinf((float)i * 0.01f)));
    }
    dense.line_to(Vec2(400.0f, 700.0f));
    dense.close();
    dil::DrawList dl4 = make_list();
    const auto    t0  = std::chrono::steady_clock::now();
    dil::fill_path(dl4, dense, 0xff000000u, dil::FillRule::Winding);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const std::vector<Tri> t4 = triangles(dl4);
    if (secs >= 2.0 || t4.size() > 200000)
        printf("  a chart of 16 000 samples: %.2f s, %d triangles\n", secs, (int)t4.size());
    check(secs < 2.0, "a fill with forty samples to a pixel is done in time that goes with its crossings");
    check(t4.size() <= 200000, "...and in triangles that go with its points");
    check(coverage(Vec2(200.3f, 650.2f), t4) > 0.99f && coverage(Vec2(200.3f, 205.2f), t4) < 0.01f,
          "...solid under its curve and bare over it");
}

// Review 2026-11-13g: a shape drawn far from the origin -- a long chart in a
// Flickable, 30 000 px and more along. A float there has steps of 1/512 px
// and coarser, and two things in the fill did not allow for that: the sign of
// a contour's area was summed from products of whole coordinates (of the
// order of 1e9: a small contour came out wound the other way, was taken for a
// hole and left unpainted -- one crossing shape in fifteen at 30 000 px), and
// the thousandth of a pixel within which the splitter takes two points for
// one, and the sweep two edges for not having changed places, was less than
// one such step (one in ten cut wrong at 100 000 px). The area is now counted
// from the contour's own first point and the two tolerances go with the size
// of the numbers, so the same shape is filled the same wherever it stands.
void test_fills_far_from_the_origin()
{
    printf("fills far from the origin\n");
    static const float kOffsets[] = { 30000.0f, 100000.0f, -100000.0f };
    uint32_t seed = 2463534242u;
    auto     rnd  = [&](int n) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return (int)(seed % (uint32_t)n);
    };
    int tested = 0, wrong_near = 0, wrong_far = 0;
    for (int shape = 0; shape < 240; ++shape)
    {
        // Two or three contours of points on a 64th of a pixel (so that moving
        // them is exact), crossing one another and themselves.
        std::vector<std::vector<Vec2>> rings((size_t)(2 + rnd(2)));
        for (std::vector<Vec2>& r : rings)
            for (int i = 0, n = 3 + rnd(9); i < n; ++i)
                r.push_back(Vec2((float)rnd(64 * 64) / 64.0f, (float)rnd(64 * 64) / 64.0f));
        const dil::FillRule rule = rnd(2) ? dil::FillRule::Winding : dil::FillRule::OddEven;
        const float         off  = kOffsets[shape % 3];

        std::vector<Tri> ts[2];
        dil::Path        near;
        for (int pass = 0; pass < 2; ++pass)
        {
            const float o = pass ? off : 0.0f;
            dil::Path   p;
            for (const std::vector<Vec2>& r : rings)
            {
                p.move_to(Vec2(r[0].x + o, r[0].y + o));
                for (size_t i = 1; i < r.size(); ++i)
                    p.line_to(Vec2(r[i].x + o, r[i].y + o));
                p.close();
            }
            // Every other one of those at 30 000 px with a mark at the origin
            // too: one shape that far across, which is counted from where it
            // starts -- the area's sign has to hold at its other end.
            if (pass && shape % 6 == 0)
            {
                p.move_to(Vec2(0.0f, 0.0f));
                p.line_to(Vec2(2.0f, 0.0f));
                p.line_to(Vec2(0.0f, 2.0f));
                p.close();
            }
            dil::DrawList dl;
            dl.begin(dil::ClipRect{ -1.0e6f, -1.0e6f, 1.0e6f, 1.0e6f });
            dil::Path cut;
            if (dil::split_crossings(p, rule, cut))
                dil::fill_path(dl, cut, 0xff000000u, dil::FillRule::OddEven);
            else
                dil::fill_path(dl, p, 0xff000000u, rule);
            ts[pass] = triangles(dl);
            if (!pass)
                near = p;
        }
        for (int k = 0; k < 40; ++k)
        {
            const Vec2 q((float)rnd(64000) / 1000.0f + 0.137f, (float)rnd(64000) / 1000.0f + 0.071f);
            if (path_dist(near, q) < 1.5f)
                continue;
            ++tested;
            const bool want = dil::path_fill_contains(near, q, rule);
            wrong_near += (cover_count(q, ts[0]) > 0) != want;
            wrong_far  += (cover_count(Vec2(q.x + off, q.y + off), ts[1]) > 0) != want;
        }
    }
    if (wrong_near || wrong_far)
        printf("  %d points: %d wrong near the origin, %d far from it\n", tested, wrong_near, wrong_far);
    check(tested > 3000 && wrong_near == 0, "crossing shapes near the origin are filled where they wind");
    check(wrong_far == 0, "...and the same 30 000 and 100 000 px away");
}

// Review 2026-11-14c: sides that lie along one line -- turned tiles corner to
// corner, whose sides run end to end; a shape with a side along part of
// another's; a spike out along a line and back. Their points are worked out
// apart, so the two sides are a rounding's worth off parallel, and the splitter
// took only an exact 0 for "parallel": it worked out where the two "cross", a
// point made of rounding somewhere along the line, and led one of them out to
// it and back. One turned tiling in thirty lost a tile (and one in seven where
// a * b - c * d is a fused multiply-add, as on arm64, which is not 0 even for
// the very same numbers). Two sides are along one line when the shorter's ends
// are within a thousandth of a pixel of the longer's line, and an end of one
// lying on the other is the vertex where they meet.
void test_sides_along_one_line()
{
    printf("sides along one line\n");
    typedef std::vector<Vec2> Ring;
    const auto wrong_points = [](const std::vector<Ring>& rings, dil::FillRule rule, uint32_t& seed, int& tested) {
        auto rnd = [&](int n) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            return (int)(seed % (uint32_t)n);
        };
        dil::Path p;
        for (const Ring& r : rings)
        {
            p.move_to(r[0]);
            for (size_t i = 1; i < r.size(); ++i)
                p.line_to(r[i]);
            p.close();
        }
        dil::DrawList dl;
        dl.begin(dil::ClipRect{ -1.0e6f, -1.0e6f, 1.0e6f, 1.0e6f });
        dil::Path cut;
        if (dil::split_crossings(p, rule, cut))
            dil::fill_path(dl, cut, 0xff000000u, dil::FillRule::OddEven);
        else
            dil::fill_path(dl, p, 0xff000000u, rule);
        const std::vector<Tri> ts = triangles(dl);
        int wrong = 0;
        for (int k = 0; k < 120; ++k)
        {
            const Vec2 q((float)rnd(200000) / 1000.0f + 0.137f, (float)rnd(200000) / 1000.0f + 0.071f);
            if (path_dist(p, q) < 1.5f)
                continue;
            ++tested;
            wrong += (cover_count(q, ts) == 1) != dil::path_fill_contains(p, q, rule);
        }
        return wrong;
    };

    // Four tiles of a turned grid, corner to corner: the one that went unfilled.
    {
        const std::vector<Ring> tiles = {
            { Vec2(49.4337959f, 112.231499f), Vec2(61.0536461f, 130.727234f), Vec2(42.5579071f, 142.347092f), Vec2(30.9380569f, 123.851349f) },
            { Vec2(79.5493851f, 119.107391f), Vec2(91.1692352f, 137.603119f), Vec2(72.6735001f, 149.222977f), Vec2(61.0536461f, 130.727234f) },
            { Vec2(42.5579071f, 142.347092f), Vec2(54.1777611f, 160.842834f), Vec2(35.6820221f, 172.462677f), Vec2(24.0621719f, 153.966949f) },
            { Vec2(72.6735001f, 149.222977f), Vec2(84.2933502f, 167.718719f), Vec2(65.7976074f, 179.338562f), Vec2(54.1777611f, 160.842834f) },
        };
        uint32_t seed = 88172645u;
        int      tested = 0, wrong = 0;
        for (int k = 0; k < 20; ++k)
            wrong += wrong_points(tiles, k & 1 ? dil::FillRule::Winding : dil::FillRule::OddEven, seed, tested);
        if (wrong)
            printf("  four tiles corner to corner: %d of %d points wrong\n", wrong, tested);
        check(tested > 1000 && wrong == 0, "tiles of a turned grid, corner to corner, are each filled");
    }

    // Many of each kind.
    uint32_t seed = 362436069u;
    auto     rnd  = [&](int n) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return (int)(seed % (uint32_t)n);
    };
    auto frnd = [&](float lo, float hi) { return lo + (hi - lo) * (float)rnd(1 << 20) / (float)(1 << 20); };
    auto lerp = [](Vec2 a, Vec2 b, float t) { return Vec2(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t); };
    auto blob = [&](float cx, float cy, float r, int n) {
        Ring        out;
        const float a0 = frnd(0.0f, 6.28f);
        for (int i = 0; i < n; ++i)
        {
            const float a  = a0 + 6.2831853f * (float)i / (float)n;
            const float rr = r * frnd(0.55f, 1.0f);
            out.push_back(Vec2(cx + cosf(a) * rr, cy + sinf(a) * rr));
        }
        return out;
    };
    int tested[3] = {}, wrong[3] = {};
    for (int shape = 0; shape < 900; ++shape)
    {
        const int         kind = shape % 3;
        const float       cx = frnd(70.0f, 130.0f), cy = frnd(70.0f, 130.0f);
        std::vector<Ring> rings;
        if (kind == 0)
        {
            // A turned grid of tiles, some left out, each its own contour.
            const float ang = frnd(0.1f, 1.4f), step = frnd(9.0f, 23.0f), ca = cosf(ang), sa = sinf(ang);
            const int   n = 2 + rnd(3);
            auto pt = [&](int i, int j) {
                return Vec2(cx + ((float)i * ca - (float)j * sa) * step, cy + ((float)i * sa + (float)j * ca) * step);
            };
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < n; ++j)
                    if (rnd(4) != 0)
                        rings.push_back({ pt(i, j), pt(i + 1, j), pt(i + 1, j + 1), pt(i, j + 1) });
            if (rings.empty())
                continue;
        }
        else if (kind == 1)
        {
            // A second contour with a side along part of a side of the first.
            Ring         a = blob(cx, cy, frnd(20.0f, 50.0f), 3 + rnd(6));
            const size_t i = (size_t)rnd((int)a.size());
            const Vec2   p = a[i], q = a[(i + 1) % a.size()];
            const float  t0 = frnd(-0.3f, 0.6f), t1 = t0 + frnd(0.2f, 0.9f);
            const Vec2   mid = lerp(p, q, 0.5f);
            const float  k = rnd(2) ? frnd(0.3f, 1.2f) : -frnd(0.2f, 0.6f);
            rings.push_back(a);
            rings.push_back({ lerp(p, q, t0), lerp(p, q, t1), Vec2(mid.x + (mid.x - cx) * k, mid.y + (mid.y - cy) * k) });
        }
        else
        {
            // A spike: out along a line, and back along it.
            Ring         a = blob(cx, cy, frnd(20.0f, 50.0f), 3 + rnd(6));
            const size_t i = (size_t)rnd((int)a.size());
            const Vec2   p = a[i];
            const Vec2   tip(p.x + frnd(-40.0f, 40.0f), p.y + frnd(-40.0f, 40.0f));
            Ring         b(a.begin(), a.begin() + (std::ptrdiff_t)i + 1);
            b.push_back(tip);
            if (rnd(2))
                b.push_back(lerp(p, tip, frnd(0.2f, 0.8f)));
            b.push_back(p);
            b.insert(b.end(), a.begin() + (std::ptrdiff_t)i + 1, a.end());
            rings.push_back(b);
        }
        wrong[kind] += wrong_points(rings, rnd(2) ? dil::FillRule::Winding : dil::FillRule::OddEven, seed, tested[kind]);
    }
    static const char* const kNames[3] = { "turned tiles", "a side along part of another", "a spike out and back" };
    for (int k = 0; k < 3; ++k)
        if (wrong[k])
            printf("  %s: %d of %d points wrong\n", kNames[k], wrong[k], tested[k]);
    check(tested[0] > 5000 && wrong[0] == 0, "turned tiles sharing sides and corners are filled, each of them");
    check(tested[1] > 5000 && wrong[1] == 0, "a shape with a side along part of another's is filled as it winds");
    check(tested[2] > 5000 && wrong[2] == 0, "a spike out along a line and back takes nothing from the shape");
}

// Review 2026-11-13g: a notch thin all the way in -- a hairline slit, what two
// contours leave between them where they nearly touch. Its tip is a sharp
// corner the fill goes round the outside of, too thin to be cut the way a
// sharp corner is (test_sharp_fill_corners), and mitered like a blunt one the
// opaque part of the fill stood back up to five pixels beyond the tip: a soft
// dent in solid colour, running on from the slit's end.
void test_a_slit_ends_at_its_tip()
{
    printf("a slit ends at its tip\n");
    // A box with a slit 0.36 px wide at its mouth cut 3.2 px into its left
    // side, pointing at (56, 16).
    dil::Path p;
    p.move_to(Vec2(48.0f, 8.0f));
    p.line_to(Vec2(47.68f, 10.24f));
    p.line_to(Vec2(53.5f, 18.0f));
    p.line_to(Vec2(56.0f, 16.0f));
    p.line_to(Vec2(53.7142868f, 18.2857151f));
    p.line_to(Vec2(54.4f, 19.2f));
    p.line_to(Vec2(64.0f, 24.0f));
    p.line_to(Vec2(56.0f, 8.0f));
    p.line_to(Vec2(50.6666679f, 5.33333302f));
    p.close();
    dil::DrawList dl = make_list();
    dil::fill_path(dl, p, 0xff000000u, dil::FillRule::Winding);
    const std::vector<Tri> ts = triangles(dl);
    // On along the slit's own line, past its tip: 0.8, 1.6 and 2.4 px.
    const Vec2 dir(0.7593f, -0.6508f);
    bool       solid = true;
    for (float d = 0.8f; d < 2.5f; d += 0.8f)
    {
        const Vec2 q(56.0f + dir.x * d, 16.0f + dir.y * d);
        if (cover_count(q, ts) < 1)
        {
            printf("  %.1f px beyond the tip: not solid\n", (double)d);
            solid = false;
        }
    }
    check(solid, "the fill is solid from the tip of a slit on");
    check(cover_count(Vec2(54.2f, 17.5f), ts) == 0, "...and the slit itself is not painted over");
}

// Review 2026-11-13g: a chart a screen high and many screens long, as one
// shape. Three things in its fill went with the square of its points:
//  * the sweep went down the screen, and at every height its row held every
//    tooth of the chart (scan_fill() now sweeps across such a shape);
//  * a chart that crosses its base line is cut into thousands of pieces, and
//    each was asked about every other -- which hold it (fill_path()'s holes),
//    and, for the upright ones, which lie along its level (PieceWinding).
// 100 000 teeth took 2 s to fill and a chart of 64 000 points crossing its
// base line 5 s to cut; both now go with the points.
void test_long_charts()
{
    printf("long charts\n");
    uint32_t seed = 88172645u;
    auto     rnd  = [&](int n) {
        seed ^= seed << 13;
        seed ^= seed >> 17;
        seed ^= seed << 5;
        return (int)(seed % (uint32_t)n);
    };
    // Teeth a pixel or so apart, 16 px tall, for 80 000 px.
    {
        dil::Path p;
        p.move_to(Vec2(0.0f, 220.0f));
        int points = 0;
        for (float x = 0.0f; x < 80000.0f; x += 0.25f + (float)rnd(64) / 64.0f, ++points)
            p.line_to(Vec2(x, 100.0f + (float)(rnd(64 * 16) - 512) / 64.0f));
        p.line_to(Vec2(80000.0f, 220.0f));
        p.close();
        dil::DrawList dl;
        dl.begin(dil::ClipRect{ -1.0e6f, -1.0e6f, 1.0e6f, 1.0e6f });
        const auto t0 = std::chrono::steady_clock::now();
        dil::fill_path(dl, p, 0xff000000u, dil::FillRule::Winding);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (secs >= 1.0)
            printf("  %d teeth: %.2f s\n", points, secs);
        check(points > 100000 && secs < 1.0, "a hundred thousand teeth in a row are filled in time that goes with them");
        // Solid under the teeth and bare over them, at both ends.
        std::vector<Tri> near_end, far_end;
        for (const Tri& t : triangles(dl))
        {
            const float lo = fminf(t.a.x, fminf(t.b.x, t.c.x)), hi = fmaxf(t.a.x, fmaxf(t.b.x, t.c.x));
            if (lo < 60.0f)
                near_end.push_back(t);
            if (hi > 79940.0f)
                far_end.push_back(t);
        }
        check(cover_count(Vec2(30.3f, 150.2f), near_end) > 0 && cover_count(Vec2(30.3f, 80.2f), near_end) == 0 &&
                  cover_count(Vec2(79970.3f, 150.2f), far_end) > 0 && cover_count(Vec2(79970.3f, 80.2f), far_end) == 0,
              "...solid under them and bare over them, from one end to the other");
    }
    // A line that keeps within half a pixel of its base, across it at nearly
    // every sample, with a spike now and then: 64 000 points over 160 000 px.
    {
        dil::Path p;
        p.move_to(Vec2(0.0f, 220.0f));
        int points = 0;
        for (float x = 1.0f; x < 160000.0f; x += 0.5f + (float)rnd(4 * 64) / 64.0f, ++points)
            p.line_to(Vec2(x, rnd(6) ? 219.5f + (float)rnd(64) / 64.0f : (float)rnd(200)));
        p.line_to(Vec2(160000.0f, 220.0f));
        p.close();
        dil::DrawList dl;
        dl.begin(dil::ClipRect{ -1.0e6f, -1.0e6f, 1.0e6f, 1.0e6f });
        const auto t0 = std::chrono::steady_clock::now();
        dil::Path  cut;
        const bool crossed = dil::split_crossings(p, dil::FillRule::Winding, cut);
        dil::fill_path(dl, crossed ? cut : p, 0xff000000u, crossed ? dil::FillRule::OddEven : dil::FillRule::Winding);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (secs >= 1.5)
            printf("  %d points across the base line: %.2f s\n", points, secs);
        check(crossed && points > 60000 && secs < 1.5,
              "a long line crossing its base line is cut and filled in time that goes with its points");
        // Right where it can be told: well inside a spike, and well clear of everything.
        const std::vector<Tri> ts = triangles(dl);
        int tested = 0, wrong = 0;
        for (int k = 0; k < 4000 && tested < 60; ++k)
        {
            const Vec2 q(100.0f + (float)rnd(400 * 16) / 16.0f + 0.03f, 20.0f + (float)rnd(190) + 0.07f);
            if (path_dist(p, q) < 1.0f)
                continue;
            ++tested;
            std::vector<Tri> close;
            for (const Tri& t : ts)
                if (fminf(t.a.x, fminf(t.b.x, t.c.x)) <= q.x && fmaxf(t.a.x, fmaxf(t.b.x, t.c.x)) >= q.x)
                    close.push_back(t);
            wrong += (cover_count(q, close) > 0) != dil::path_fill_contains(p, q, dil::FillRule::Winding);
        }
        check(tested >= 20 && wrong == 0, "...and painted where it winds");
    }
    // 40 000 marks in one path -- a scatter plot, a page of glyphs: each was
    // asked which of all the others it lies inside.
    {
        dil::Path p;
        for (int i = 0; i < 40000; ++i)
        {
            const float x = (float)(i % 400) * 6.0f, y = (float)(i / 400) * 6.0f;
            p.move_to(Vec2(x, y));
            p.line_to(Vec2(x + 4.0f, y));
            p.line_to(Vec2(x + 4.0f, y + 4.0f));
            p.line_to(Vec2(x, y + 4.0f));
            p.close();
        }
        dil::DrawList dl;
        dl.begin(dil::ClipRect{ -1.0e6f, -1.0e6f, 1.0e6f, 1.0e6f });
        const auto t0 = std::chrono::steady_clock::now();
        dil::fill_path(dl, p, 0xff000000u, dil::FillRule::Winding);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (secs >= 0.5)
            printf("  40 000 marks: %.2f s%c", secs, 10);
        check(secs < 0.5, "forty thousand marks in one path are filled in time that goes with them");
    }
}

// A ring seen whole from the mean of its points is filled as a fan from
// there, with no ears cut and no search for crossings (review 2026-11-15: an
// outline redrawn every frame spent three quarters of its fill on those). The
// fan has to be the same shape, each part once -- and a ring that is NOT seen
// from there (a C, an L, a spiral arm) has to go the old way.
void test_rings_seen_from_their_middle()
{
    printf("rings seen from their middle\n");
    const float tau = 6.2831853f;
    const auto  opaque = [](const dil::Path& p) {
        dil::DrawList dl = make_list();
        dil::fill_path(dl, p, 0xFFFFFFFFu, dil::FillRule::Winding);
        int n = 0;
        for (const Tri& t : triangles(dl))
            n += t.aa == 255 && t.ab == 255 && t.ac == 255;
        return n;
    };

    // A cog and a flower: reflex corners all the way round, which is what
    // made the ears slow. A fan has a triangle per point; ears two fewer.
    dil::Path cog;
    for (int i = 0; i < 80; ++i)
    {
        const float a = tau * (float)i / 80.0f, r = (i / 2) % 2 ? 80.0f : 60.0f;
        const Vec2  q(100.0f + cosf(a) * r, 100.0f + sinf(a) * r);
        if (i == 0)
            cog.move_to(q);
        else
            cog.line_to(q);
    }
    cog.close();
    check_fill("cog", cog, dil::FillRule::Winding, Vec2(10, 10), Vec2(190, 190));
    check(opaque(cog) >= 80, "a cog is fanned from its middle");

    dil::Path flower;
    for (int i = 0; i < 97; ++i)
    {
        const float a = tau * (float)i / 97.0f, r = 60.0f + 14.0f * cosf(7.0f * a);
        const Vec2  q(100.0f + cosf(a) * r, 100.0f + sinf(a) * r);
        if (i == 0)
            flower.move_to(q);
        else
            flower.line_to(q);
    }
    flower.close();
    check_fill("flower", flower, dil::FillRule::Winding, Vec2(10, 10), Vec2(190, 190));
    check_fill("flower odd-even", flower, dil::FillRule::OddEven, Vec2(10, 10), Vec2(190, 190));
    check(opaque(flower) >= 97, "a flower is fanned from its middle");

    // Wound the other way round: still one shape.
    dil::Path back;
    for (int i = 0; i < 60; ++i)
    {
        const float a = -tau * (float)i / 60.0f, r = 50.0f + 20.0f * cosf(5.0f * a);
        const Vec2  q(100.0f + cosf(a) * r, 100.0f + sinf(a) * r);
        if (i == 0)
            back.move_to(q);
        else
            back.line_to(q);
    }
    back.close();
    check_fill("flower wound backwards", back, dil::FillRule::Winding, Vec2(10, 10), Vec2(190, 190));

    // Not seen from the middle: the mean of a C's points is in its mouth, and
    // an L's is in the corner it does not have.
    dil::Path c;
    c.move_to(Vec2(20, 20));
    c.line_to(Vec2(180, 20));
    c.line_to(Vec2(180, 60));
    c.line_to(Vec2(60, 60));
    c.line_to(Vec2(60, 140));
    c.line_to(Vec2(180, 140));
    c.line_to(Vec2(180, 180));
    c.line_to(Vec2(20, 180));
    c.close();
    check_fill("C", c, dil::FillRule::Winding, Vec2(10, 10), Vec2(190, 190));
    check(opaque(c) == 6, "a C is cut into ears");

    dil::Path l;
    l.move_to(Vec2(20, 20));
    l.line_to(Vec2(50, 20));
    l.line_to(Vec2(50, 150));
    l.line_to(Vec2(180, 150));
    l.line_to(Vec2(180, 180));
    l.line_to(Vec2(20, 180));
    l.close();
    check_fill("L", l, dil::FillRule::Winding, Vec2(10, 10), Vec2(190, 190));

    // A spiral arm goes round its middle more than once without crossing
    // itself: every edge turns the same way about it, and a fan would paint
    // the turns over one another.
    dil::Path arm;
    for (int i = 0; i <= 80; ++i)
    {
        const float a = tau * 2.0f * (float)i / 80.0f, r = 20.0f + 60.0f * (float)i / 80.0f;
        const Vec2  q(100.0f + cosf(a) * r, 100.0f + sinf(a) * r);
        if (i == 0)
            arm.move_to(q);
        else
            arm.line_to(q);
    }
    for (int i = 80; i >= 0; --i)
    {
        const float a = tau * 2.0f * (float)i / 80.0f, r = 8.0f + 60.0f * (float)i / 80.0f;
        arm.line_to(Vec2(100.0f + cosf(a) * r, 100.0f + sinf(a) * r));
    }
    arm.close();
    check_fill("spiral arm", arm, dil::FillRule::Winding, Vec2(10, 10), Vec2(190, 190));

    // Random rings: each point further round than the last (seen from the
    // centre they are made about, which is not their mean), at any radius --
    // and the same with some points pulled back, so that some are not.
    uint32_t seed = 20261115u;
    const auto rnd = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return (float)(seed >> 8) / 16777216.0f;
    };
    int tested = 0, wrong = 0, twice = 0, fans = 0;
    for (int shape = 0; shape < 400; ++shape)
    {
        const int   n     = 3 + (int)(rnd() * 60.0f);
        const bool  rough = shape % 2 == 1;
        const float cx = 100.0f + rnd() * 3.0f, cy = 100.0f + rnd() * 3.0f;
        dil::Path   p;
        for (int i = 0; i < n; ++i)
        {
            float       a = tau * ((float)i + rnd() * 0.9f) / (float)n;
            const float r = 6.0f + rnd() * 84.0f;
            if (rough && rnd() < 0.15f)
                a -= tau * rnd() * 0.2f;
            const Vec2 q(cx + cosf(a) * r, cy + sinf(a) * r);
            if (i == 0)
                p.move_to(q);
            else
                p.line_to(q);
        }
        p.close();
        dil::DrawList dl = make_list();
        dil::Path     split;
        if (dil::split_crossings(p, dil::FillRule::Winding, split))
            dil::fill_path(dl, split, 0xFFFFFFFFu, dil::FillRule::OddEven);
        else
            dil::fill_path(dl, p, 0xFFFFFFFFu, dil::FillRule::Winding);
        const std::vector<Tri> ts = triangles(dl);
        int solid = 0;
        for (const Tri& t : ts)
            solid += t.aa == 255 && t.ab == 255 && t.ac == 255;
        fans += solid >= n;
        for (float y = 6.0f; y <= 196.0f; y += 3.0f)
            for (float x = 6.0f; x <= 196.0f; x += 3.0f)
            {
                const Vec2 q(x + 0.37f, y + 0.41f);
                if (path_dist(p, q) < 1.5f)
                    continue;
                ++tested;
                const bool want = dil::path_fill_contains(p, q, dil::FillRule::Winding);
                const int  got  = cover_count(q, ts);
                wrong += (got > 0) != want;
                twice += got > 1;
            }
    }
    printf("  %-28s %5d points, %d wrong, %d twice, %d fanned\n", "400 random rings", tested, wrong, twice, fans);
    check(wrong == 0, "random rings: the fill is the shape");
    check(twice == 0, "random rings: nothing painted twice");
    check(fans > 50, "random rings: the ones seen from their middle are fanned");
}

int main()
{
    test_stroke_overlaps();
    test_crossing_fills();
    test_rings_seen_from_their_middle();
    test_touching_fills();
    test_sharp_fill_corners();
    test_fill_spans_are_not_cut_at_every_point();
    test_fills_far_from_the_origin();
    test_sides_along_one_line();
    test_a_slit_ends_at_its_tip();
    test_long_charts();
    test_lone_moves();
    test_wide_strokes_on_tight_curves();
    test_hairpin_strokes();
    test_round_caps_are_watertight();
    test_dashes();
    test_hits();
    test_miter();
    printf("%d of %d checks failed\n", failures, checks);
    return failures ? 1 : 0;
}
