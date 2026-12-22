// icon-test.dil and icon-sheet.dil driven through
// dil::test::Screen<T> instead of icon-test.cpp's hand-rolled frame(). Same
// screens, same checks, same CPU rasteriser over dil::draw_list().
//
//   .\tests\controls-core\icon-dtest.ps1
//
// No window and no GL. What a frame put in the draw list is rasterised here, on
// the CPU, from the triangles and their vertex colours -- the anti-aliased
// fringe is vertex alpha, so this is what the GPU would have made to within
// rounding -- and the test looks at pixels. The sheet of the 35 an app icons
// is written to build\icon-dtest-material\sheet-dil.ppm for
// an app's suite, which sets it beside the own rendering.
#include <math.h>
#include <stdio.h>
#include <string.h>

#define NOMINMAX
#ifdef _WIN32
#include <windows.h>   // GetModuleFileNameA: the sheet goes beside the exe
#else
#include <limits.h>
#include <unistd.h>
#endif
#include <chrono>
#include <thread>

#include <algorithm>
#include <string>
#include <vector>

#define private public
#include "icon-sheet.dil.h"
#include "icon-test.dil.h"
#include "theme.dil.h"
#undef private

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

namespace {

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

//-----------------------------------------------------------------------------
// A rasteriser for the draw list
//-----------------------------------------------------------------------------

struct Pixel
{
    float r = 0, g = 0, b = 0, a = 0;   // straight (not premultiplied) colour and coverage
};

struct Raster
{
    int                w = 0, h = 0;
    std::vector<Pixel> px;

    Raster(int ww, int hh) : w(ww), h(hh), px((size_t)ww * hh) {}

    const Pixel& at(int x, int y) const { return px[(size_t)y * w + x]; }

    // Source-over, as the GPU does it: the source is premultiplied, as a
    // DrawList vertex's colour is (dil_draw.h), and the pixel keeps straight
    // colour, which is what the checks compare.
    void blend(int x, int y, float r, float g, float b, float a)
    {
        Pixel& d = px[(size_t)y * w + x];
        const float oa = a + d.a * (1.0f - a);
        if (oa <= 0.0f)
            return;
        d.r = (r + d.r * d.a * (1.0f - a)) / oa;
        d.g = (g + d.g * d.a * (1.0f - a)) / oa;
        d.b = (b + d.b * d.a * (1.0f - a)) / oa;
        d.a = oa;
    }

    void fill(float r, float g, float b, float a)
    {
        for (Pixel& p : px)
            p = Pixel{ r, g, b, a };
    }

    void draw(const dil::DrawList& dl)
    {
        const auto& v = dl.vertices();
        const auto& idx = dl.indices();
        for (const dil::DrawCmd& c : dl.commands())
        {
            // No window began this list, so nothing pushed the outermost clip:
            // a run whose clip is all zeros is one with no clip at all.
            const bool unclipped = c.clip.x0 == 0.0f && c.clip.y0 == 0.0f && c.clip.x1 == 0.0f &&
                                   c.clip.y1 == 0.0f;
            if (c.pass != 0 || (c.clip.empty() && !unclipped))
                continue;
            const dil::ClipRect clip = unclipped ? dil::ClipRect{ 0.0f, 0.0f, (float)w, (float)h } : c.clip;
            for (uint32_t i = 0; i + 2 < c.elem_count; i += 3)
                tri(v[idx[c.idx_offset + i]], v[idx[c.idx_offset + i + 1]],
                    v[idx[c.idx_offset + i + 2]], clip);
        }
    }

    // Whether the edge from `p` to `q` of a triangle of signed area `area`
    // is a top or a left one: the triangle's own, where a pixel's centre
    // lies exactly on it.
    static bool owns(dil::Vec2 p, dil::Vec2 q, float area)
    {
        const float dx = area > 0.0f ? q.x - p.x : p.x - q.x;
        const float dy = area > 0.0f ? q.y - p.y : p.y - q.y;
        return dy < 0.0f || (dy == 0.0f && dx > 0.0f);
    }

    // Pixel centres, barycentric colour: what a GPU does without multisampling.
    void tri(const dil::DrawVert& a, const dil::DrawVert& b, const dil::DrawVert& c,
             const dil::ClipRect& clip)
    {
        const float minx = fminf(a.pos.x, fminf(b.pos.x, c.pos.x));
        const float maxx = fmaxf(a.pos.x, fmaxf(b.pos.x, c.pos.x));
        const float miny = fminf(a.pos.y, fminf(b.pos.y, c.pos.y));
        const float maxy = fmaxf(a.pos.y, fmaxf(b.pos.y, c.pos.y));
        const int   x0 = std::max(0, (int)floorf(fmaxf(minx, clip.x0)));
        const int   x1 = std::min(w - 1, (int)ceilf(fminf(maxx, clip.x1)));
        const int   y0 = std::max(0, (int)floorf(fmaxf(miny, clip.y0)));
        const int   y1 = std::min(h - 1, (int)ceilf(fminf(maxy, clip.y1)));

        const float area = (b.pos.x - a.pos.x) * (c.pos.y - a.pos.y) -
                           (c.pos.x - a.pos.x) * (b.pos.y - a.pos.y);
        if (fabsf(area) < 1e-6f)
            return;

        auto chan = [](uint32_t col, int shift) { return (float)((col >> shift) & 255u) / 255.0f; };
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                const float px_ = (float)x + 0.5f, py = (float)y + 0.5f;
                if (px_ < clip.x0 || px_ >= clip.x1 || py < clip.y0 || py >= clip.y1)
                    continue;
                const float w0 = ((b.pos.x - px_) * (c.pos.y - py) - (c.pos.x - px_) * (b.pos.y - py)) / area;
                const float w1 = ((c.pos.x - px_) * (a.pos.y - py) - (a.pos.x - px_) * (c.pos.y - py)) / area;
                const float w2 = ((a.pos.x - px_) * (b.pos.y - py) - (b.pos.x - px_) * (a.pos.y - py)) / area;
                if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f)
                    continue;
                // A centre exactly on an edge is one triangle's, not both
                // its neighbours': the GPU's top-left rule. Counting it for
                // both painted a see-through shape twice along every edge
                // two of its triangles share -- the diagonals of a square
                // filled as a fan from its middle (review 2026-11-15; real
                // OpenGL paints each such pixel once).
                if ((w0 == 0.0f && !owns(b.pos, c.pos, area)) || (w1 == 0.0f && !owns(c.pos, a.pos, area)) ||
                    (w2 == 0.0f && !owns(a.pos, b.pos, area)))
                    continue;
                float col[4];
                for (int k = 0; k < 4; ++k)
                {
                    const int sh = k * 8;   // 0xAABBGGRR
                    col[k] = w0 * chan(a.col, sh) + w1 * chan(b.col, sh) + w2 * chan(c.col, sh);
                }
                blend(x, y, col[0], col[1], col[2], col[3]);
            }
    }

    bool save_ppm(const char* path) const
    {
        // A file just written can be held a moment by whatever scans it; under
        // all of tests\dil-test.ps1 at once the open failed (2026-10-24).
        FILE* f = nullptr;
        for (int i = 0; i < 20 && !(f = fopen(path, "wb")); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!f)
            return false;
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (const Pixel& p : px)
        {
            // Over white, which is what a picture on paper looks like.
            const float a = p.a;
            const unsigned char rgb[3] = {
                (unsigned char)lroundf(255.0f * (p.r * a + (1.0f - a))),
                (unsigned char)lroundf(255.0f * (p.g * a + (1.0f - a))),
                (unsigned char)lroundf(255.0f * (p.b * a + (1.0f - a))),
            };
            fwrite(rgb, 1, 3, f);
        }
        fclose(f);
        return true;
    }
};

// The last frame, rasterised.
Raster capture(int w, int h)
{
    Raster r(w, h);
    r.draw(dil::draw_list());
    return r;
}

bool near_px(const Pixel& p, float r, float g, float b, float a, float tol = 0.03f)
{
    if (fabsf(p.a - a) > tol)
        return false;
    if (a < 0.02f)
        return true;   // no colour to speak of
    return fabsf(p.r - r) <= tol && fabsf(p.g - g) <= tol && fabsf(p.b - b) <= tol;
}

// A pixel `dx`, `dy` into an item.
const Pixel& at(const Raster& r, const dil::Item& it, float dx, float dy)
{
    return r.at((int)(it.frame.x + dx), (int)(it.frame.y + dy));
}

std::string describe(const Pixel& p)
{
    char buf[80];
    snprintf(buf, sizeof(buf), "rgba(%.2f %.2f %.2f %.2f)", (double)p.r, (double)p.g, (double)p.b,
             (double)p.a);
    return buf;
}

void expect(const Raster& r, const dil::Item& it, float dx, float dy, float cr, float cg, float cb,
            float ca, const std::string& what)
{
    const Pixel& p = at(r, it, dx, dy);
    check(near_px(p, cr, cg, cb, ca), what + " -- got " + describe(p));
}

} // namespace

DIL_TEST(Icon, shapes)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 1000.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    Screen<ui::IconTest> s(o);
    s.frames(4);
    const Raster r = capture(400, 1000);
    if (getenv("ICON_DEBUG"))
    {
        const auto& dl = dil::draw_list();
        printf("cmds %d verts %d idx %d\n", (int)dl.commands().size(), (int)dl.vertices().size(), (int)dl.indices().size());
        for (const dil::DrawCmd& c : dl.commands())
            printf("cmd pass %d clip %.0f %.0f %.0f %.0f elems %u\n", c.pass, (double)c.clip.x0, (double)c.clip.y0, (double)c.clip.x1, (double)c.clip.y1, c.elem_count);
        for (size_t i = 0; i < 12 && i < dl.vertices().size(); ++i)
            printf("v %zu pos %.1f %.1f col %08x\n", i, (double)dl.vertices()[i].pos.x, (double)dl.vertices()[i].pos.y, dl.vertices()[i].col);
        printf("square frame %.1f %.1f %.1f %.1f\n", (double)s->n_square_.frame.x, (double)s->n_square_.frame.y, (double)s->n_square_.frame.w, (double)s->n_square_.frame.h);
    }

    // Each of these is a 10-unit viewBox in a 100 px box: 10 px a unit.
    expect(r, s->n_square_, 50, 50, 1, 0, 0, 1, "a rect fills its middle");
    expect(r, s->n_square_, 10, 10, 0, 0, 0, 0, "and leaves the corner alone");
    expect(r, s->n_square_, 17, 50, 0, 0, 0, 0, "outside its left edge (x = 20)");
    expect(r, s->n_square_, 23, 50, 1, 0, 0, 1, "inside its left edge");
    expect(r, s->n_square_, 77, 77, 1, 0, 0, 1, "inside its far corner");
    expect(r, s->n_square_, 83, 50, 0, 0, 0, 0, "outside its right edge (x = 80)");

    // Two circles in one path, evenodd: a ring, radii 20 and 40 px.
    expect(r, s->n_ring_, 50, 50, 0, 0, 0, 0, "a ring is empty in the middle (evenodd)");
    expect(r, s->n_ring_, 50, 80, 0, 0, 1, 1, "and blue between the radii");
    expect(r, s->n_ring_, 50, 95, 0, 0, 0, 0, "and empty outside");
    expect(r, s->n_ring_, 78, 50, 0, 0, 1, 1, "on the right of it too");

    // translate(5 0) scale(0.5) on a 10x10 rect: x 5..10, y 0..5.
    expect(r, s->n_moved_, 75, 25, 0, 1, 0, 1, "a transform moves and shrinks the rect");
    expect(r, s->n_moved_, 25, 75, 0, 0, 0, 0, "nothing where it was");
    expect(r, s->n_moved_, 25, 25, 0, 0, 0, 0, "nor to the left of it");

    // stroke: style wins over the attribute, butt caps, 2 units wide.
    expect(r, s->n_bar_, 50, 50, 1, 0.502f, 0, 1, "a stroke takes `style` over the attribute");
    expect(r, s->n_bar_, 50, 35, 0, 0, 0, 0, "and is as wide as it says: above");
    expect(r, s->n_bar_, 50, 65, 0, 0, 0, 0, "and below");
    expect(r, s->n_bar_, 5, 50, 0, 0, 0, 0, "and butt caps stop at the end (x = 10)");
    expect(r, s->n_bar_, 15, 50, 1, 0.502f, 0, 1, "having begun there");

    // opacity multiplies into the alpha of everything under it.
    expect(r, s->n_faded_, 50, 50, 0, 0, 0, 0.5f, "opacity is alpha");

    // Contours that cross are filled by the rule, as a Shape fills them: split
    // where they cross first (fill_path() alone ear-clipped the star into
    // triangles reaching past it, and filled the squares' overlap).
    expect(r, s->n_star_, 50, 50, 1, 1, 0, 1, "a self-crossing star is filled in the middle (nonzero)");
    expect(r, s->n_star_, 50, 15, 1, 1, 0, 1, "and in its points");
    expect(r, s->n_star_, 50, 75, 0, 0, 0, 0, "and empty in the notch between two points");
    expect(r, s->n_star_, 25, 70, 0, 0, 0, 0, "and beside its lower left point");
    expect(r, s->n_overlap_, 50, 50, 0, 0, 0, 0, "two squares overlapping under evenodd leave a hole");
    expect(r, s->n_overlap_, 25, 25, 0, 1, 1, 1, "and fill the first");
    expect(r, s->n_overlap_, 75, 75, 0, 1, 1, 1, "and the second");

    // tint replaces the colour and keeps the shape.
    expect(r, s->n_tinted_, 50, 50, 0, 0, 1, 1, "a tint replaces the colour");
    expect(r, s->n_tinted_, 10, 10, 0, 0, 0, 0, "and leaves the shape as it was");

    // natural size: the file's, in dp.
    check(fabsf(s->n_natural_.frame.w - 10.0f) < 0.01f && fabsf(s->n_natural_.frame.h - 10.0f) < 0.01f,
          "an Image with no size is as large as the SVG says: " +
              std::to_string(s->n_natural_.frame.w) + "x" + std::to_string(s->n_natural_.frame.h));

    // A name worked out while running finds the icon compiled from ICONS.
    check(s->n_named_.status() == (int)dil::ImageStatus::Ready, "a name finds its icon");
    check(s->n_named_.pixel_size().w == 24.0f, "and its size");
    int inked = 0;
    for (int y = 0; y < 48; ++y)
        for (int x = 0; x < 48; ++x)
            inked += at(r, s->n_named_, (float)x, (float)y).a > 0.5f;
    check(inked > 60, "and draws it (" + std::to_string(inked) + " opaque pixels)");
    // The + of add.svg: the middle of a 48 px box is on both bars.
    expect(r, s->n_named_, 24, 24, 0, 0, 0, 1, "the middle of the plus is inked");
    expect(r, s->n_named_, 6, 6, 0, 0, 0, 0, "and its corner is not");

    // The same name, changed: another icon, and nothing when there is none.
    s->set_name("icons/close.svg");
    s.frames(2);
    {
        const Raster r2 = capture(400, 1000);
        expect(r2, s->n_named_, 24, 24, 0, 0, 0, 1, "close.svg's cross crosses in the middle");
        expect(r2, s->n_named_, 24, 6, 0, 0, 0, 0, "and add.svg's top bar is gone");
    }

    // An IconLabel, which is what every button-like control shows: its
    // picture is drawn, tinted with iconColor.
    int red = 0;
    for (int y = 0; y < (int)s->n_lab_.dil_item_().frame.h; ++y)
        for (int x = 0; x < (int)s->n_lab_.dil_item_().frame.w; ++x)
        {
            const Pixel& p = at(r, s->n_lab_.dil_item_(), (float)x, (float)y);
            // The bars of add.svg are 1.5 px wide at 18 px: mostly fringe.
            red += p.a > 0.3f && p.r > 0.9f && p.g < 0.1f && p.b < 0.1f;
        }
    if (getenv("ICON_DEBUG"))
    {
        const dil::Item& it = s->n_lab_.dil_item_();
        printf("lab frame %.1f %.1f %.1f %.1f\n", (double)it.frame.x, (double)it.frame.y, (double)it.frame.w, (double)it.frame.h);
        // The draw list's runs that touch the label, and their vertex colours.
        const auto& dl = dil::draw_list();
        for (const dil::DrawCmd& c : dl.commands())
        {
            bool hit = false;
            for (uint32_t i = 0; i < c.elem_count && !hit; ++i)
            {
                const dil::DrawVert& v = dl.vertices()[dl.indices()[c.idx_offset + i]];
                hit = v.pos.x >= it.frame.x && v.pos.x <= it.frame.x + it.frame.w &&
                      v.pos.y >= it.frame.y && v.pos.y <= it.frame.y + it.frame.h;
            }
            if (!hit)
                continue;
            printf("lab cmd pass %d clip %.0f %.0f %.0f %.0f elems %u tex %p tex_pass %d\n", c.pass, (double)c.clip.x0,
                   (double)c.clip.y0, (double)c.clip.x1, (double)c.clip.y1, c.elem_count, (void*)(uintptr_t)c.tex, c.tex_pass);
            for (uint32_t i = 0; i < c.elem_count && i < 24; ++i)
            {
                const dil::DrawVert& v = dl.vertices()[dl.indices()[c.idx_offset + i]];
                printf("  v pos %.2f %.2f col %08x\n", (double)v.pos.x, (double)v.pos.y, v.col);
            }
        }
        for (int y = 0; y < 18; y += 3)
        {
            for (int x = 0; x < 18; x += 3)
            {
                const Pixel& p = at(r, it, (float)x, (float)y);
                printf(" %.1f/%.1f/%.1f/%.1f", (double)p.r, (double)p.g, (double)p.b, (double)p.a);
            }
            printf("\n");
        }
    }
    check(red > 20, "an IconLabel shows its icon in its iconColor (" + std::to_string(red) +
                        " red pixels in " + std::to_string(s->n_lab_.dil_item_().frame.w) + "x" +
                        std::to_string(s->n_lab_.dil_item_().frame.h) + ")");
}

DIL_TEST(Icon, sheet)
{
    dil::test::ScreenOptions o;
    o.width  = 672.0f;
    o.height = 480.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    Screen<ui::IconSheet> s(o);
    s.frames(4);
    Raster r(672, 480);
    r.fill(1, 1, 1, 1);
    r.draw(dil::draw_list());
    // Beside the exe (build\icon-dtest-<style>\), whatever directory it was
    // started from.
#ifdef _WIN32
    char exe[MAX_PATH] = {};
    ::GetModuleFileNameA(nullptr, exe, MAX_PATH);
#else
    char exe[PATH_MAX] = {};
    if (readlink("/proc/self/exe", exe, sizeof exe - 1) < 0)
        exe[0] = 0;
#endif
    std::string sheet = exe;
    sheet = sheet.substr(0, sheet.find_last_of("\\/") + 1) + "sheet-dil.ppm";
    check(r.save_ppm(sheet.c_str()), "the sheet is written to " + sheet);

    int ink = 0;
    for (const Pixel& p : r.px)
        ink += p.r < 0.5f;
    check(ink > 5000, "the sheet has ink on it (" + std::to_string(ink) + " dark pixels)");
}
