// paint-cache-test.dil driven through
// dil::test::Screen<T> instead of paint-cache-test.cpp's hand-rolled
// frame(). Same screen, same checks: dilc gave `card` a recording, the
// recording is replayed rather than painted, and what a replay puts in the
// draw list is exactly what painting would have -- vertices, indices,
// commands and clips -- however the card is moved, clipped, faded or
// resized, and whatever changes beside it.
//
//   .\tests\runtime-platform\paint-cache-dtest.ps1
//
// No window and no GL: the font atlas hands out texture 0, which is still a
// texture id a command carries. A system font is loaded so text has glyphs.
#include "paint-cache-test.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <string.h>

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    o.dt     = 0.016f;
    return o;
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

// What a frame put in the draw list, compared field by field.
struct Snapshot
{
    std::vector<dil::DrawVert> vtx;
    std::vector<dil::DrawIdx>  idx;
    std::vector<dil::DrawCmd>  cmds;
};

Snapshot take()
{
    const dil::DrawList& dl = dil::draw_list();
    Snapshot s;
    s.vtx = dl.vertices();
    s.idx = dl.indices();
    for (const dil::DrawCmd& c : dl.commands())
        if (c.elem_count)
            s.cmds.push_back(c);
    return s;
}

// What reaches the screen: every triangle under a clip that shows anything,
// with its clip, texture and corners. Two lists can differ in what they keep
// under a clip that shows nothing -- a replay drops a run its clip empties,
// painting may still write it -- and draw the same.
struct Tri
{
    dil::ClipRect  clip;
    dil::TextureId tex;
    dil::DrawVert  v[3];
};

std::vector<Tri> visible(const Snapshot& s)
{
    std::vector<Tri> out;
    for (const dil::DrawCmd& c : s.cmds)
    {
        if (c.clip.empty())
            continue;
        for (uint32_t i = 0; i + 2 < c.elem_count; i += 3)
        {
            Tri t;
            t.clip = c.clip;
            t.tex  = c.tex;
            for (int k = 0; k < 3; ++k)
                t.v[k] = s.vtx[s.idx[c.idx_offset + i + (uint32_t)k]];
            out.push_back(t);
        }
    }
    return out;
}

bool same(const Snapshot& a, const Snapshot& b, std::string& why)
{
    const std::vector<Tri> x = visible(a), y = visible(b);
    if (x.size() != y.size())
    {
        why = "visible triangles " + std::to_string(x.size()) + " vs " + std::to_string(y.size());
        return false;
    }
    for (size_t i = 0; i < x.size(); ++i)
    {
        const Tri& p = x[i];
        const Tri& q = y[i];
        if (p.clip.x0 != q.clip.x0 || p.clip.y0 != q.clip.y0 || p.clip.x1 != q.clip.x1 ||
            p.clip.y1 != q.clip.y1 || p.tex != q.tex)
        {
            why = "triangle " + std::to_string(i) + ": clip or texture differs";
            return false;
        }
        for (int k = 0; k < 3; ++k)
        {
            // Positions to a thousandth of a pixel: a replay adds where the card
            // is now to where it was relative to its corner, painting adds the
            // same numbers in another order, and the last float bit can differ.
            const dil::DrawVert& u = p.v[k];
            const dil::DrawVert& w = q.v[k];
            if (fabsf(u.pos.x - w.pos.x) > 1e-3f || fabsf(u.pos.y - w.pos.y) > 1e-3f ||
                u.uv.x != w.uv.x || u.uv.y != w.uv.y || u.col != w.col)
            {
                char buf[200];
                snprintf(buf, sizeof buf, "triangle %d corner %d: %.4f,%.4f %08x vs %.4f,%.4f %08x",
                         (int)i, k, u.pos.x, u.pos.y, u.col, w.pos.x, w.pos.y, w.col);
                why = buf;
                return false;
            }
        }
    }
    return true;
}

// One frame drawn from the recordings and the same frame painted, compared.
void matches_painting(Screen<ui::PaintCacheTest>& s, const std::string& what)
{
    s.frame();
    const Snapshot cached = take();
    dil::set_paint_caching(false);
    s.frame();
    const Snapshot painted = take();
    dil::set_paint_caching(true);
    std::string why;
    const bool ok = same(cached, painted, why);
    check(ok, what + ": a replay draws what painting draws (" + why + ")");
    check(!visible(cached).empty(), what + ": something was drawn");
}

unsigned long long replayed() { return dil::paint_cache_counters().replayed; }
unsigned long long recorded() { return dil::paint_cache_counters().recorded; }

} // namespace

DIL_TEST(PaintCache, a_cache_that_goes_gives_its_bytes_back)
{
    // dilc's static subtrees are members of the generated class, so a delegate
    // copy takes one with it: what it recorded stops counting then, or the
    // total passes the budget and no container earns a cache again.
    const size_t before = dil::paint_cache_counters().bytes;
    {
        Screen<ui::PaintCacheTest> s(opts());
        s.frames(3);
        check(dil::paint_cache_counters().bytes > before, "the card's recording is counted while it lives");
    }
    check(dil::paint_cache_counters().bytes == before, "and gives its bytes back with the screen");
}

DIL_TEST(PaintCache, replays_match_painting)
{
    const char* const kFonts[] = { "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf",
                                   "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                   "/usr/share/fonts/dejavu/DejaVuSans.ttf",
                                   "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
                                   "/System/Library/Fonts/Supplemental/Arial.ttf", "/Library/Fonts/Arial Unicode.ttf",
                                   "/System/Library/Fonts/Geneva.ttf" };
    dil::font::Face* face = dil::font::load_first(kFonts, (int)(sizeof kFonts / sizeof kFonts[0]));
    check(face != nullptr, "a system font to draw text with");
    dil::font::set_default(face, 14.0f);

    // dilc's static subtrees, on their own: the counts below are the card's.
    // Caches made on the fly (P1, 2026-10-15) record the rest of the screen
    // too; their replays are checked against painting by the preview's
    // --check-paint.
    dil::set_dynamic_paint_caching(false);

    // Screen<T>'s constructor already runs one frame of its own ("an item's
    // fields are not valid until laid out once", dil_test_screen.h) -- that
    // first frame is the one that records the card, so r0/p0 are read
    // *before* constructing it, not after (the shape T8's own views_dtest.cpp
    // port already had to account for).
    unsigned long long r0 = recorded(), p0 = replayed();
    Screen<ui::PaintCacheTest> s(opts());
    check(recorded() == r0 + 1, "the first frame records the card");
    r0 = recorded();
    s.frames(2);
    check(recorded() == r0, "an unchanged card is not recorded again");
    check(replayed() >= p0 + 2, "an unchanged card is replayed");

    matches_painting(s, "at rest");

    // Something beside it changes: still replayed.
    r0 = recorded();
    s->set_taps(5);
    s.frame();
    check(recorded() == r0, "a change beside the card leaves its recording alone");
    matches_painting(s, "beside it changed");

    // Moved, as a scroll would move it: replayed at the new place, and clipped
    // by the viewport where it now reaches past it.
    for (float off : { -40.0f, 60.0f, -300.0f, 13.5f })
    {
        r0 = recorded();
        s->set_off(off);
        s.frame();
        check(recorded() == r0, "moved by " + std::to_string(off) + ": replayed, not recorded");
        matches_painting(s, "moved by " + std::to_string(off));
    }

    // Faded: drawn at another opacity, so recorded again.
    r0 = recorded();
    s->set_fade(0.5f);
    s.frame();
    check(recorded() == r0 + 1, "a new opacity records again");
    matches_painting(s, "half transparent");
    s->set_fade(1.0f);

    // Resized: its text wraps differently, so recorded again.
    r0 = recorded();
    s->set_cardWidth(150.0f);
    s.frame();
    check(recorded() == r0 + 1, "a new size records again");
    matches_painting(s, "narrower");

    // The fonts changed: recorded again.
    r0 = recorded();
    dil::font::set_default(face, 16.0f);
    s.frame();
    check(recorded() == r0 + 1, "a font change records again");
    matches_painting(s, "bigger text");

    // Written from outside, as the preview's inspector does.
    r0 = recorded();
    dil::invalidate_paint_caches();
    s.frame();
    check(recorded() == r0 + 1, "invalidate_paint_caches() records again");

    // Off: nothing recorded or replayed.
    dil::set_paint_caching(false);
    r0 = recorded();
    p0 = replayed();
    s.frame();
    check(recorded() == r0 && replayed() == p0, "with caching off the card is painted");
    dil::set_paint_caching(true);
}

// P1 (2026-10-15): with caches made on the fly as well, every frame drawn from
// recordings is still what painting draws -- unchanged, after a change beside
// the card, moved by whole and by part pixels, faded, resized, re-fonted.
DIL_TEST(PaintCache, dynamic_replays_match_painting)
{
    dil::set_dynamic_paint_caching(true);
    dil::set_paint_caching(true);
    Screen<ui::PaintCacheTest> s(opts());
    s.frames(3);
    const unsigned long long p0 = replayed();
    s.frames(2);
    check(replayed() > p0, "something is replayed once it has drawn the same twice");
    matches_painting(s, "dynamic, at rest");
    s->set_taps(7);
    s.frame();
    matches_painting(s, "dynamic, beside it changed");
    for (float off : { -40.0f, 60.0f, 13.5f, 0.0f })
    {
        s->set_off(off);
        s.frames(2);
        matches_painting(s, "dynamic, moved by " + std::to_string(off));
    }
    s->set_fade(0.5f);
    s.frames(2);
    matches_painting(s, "dynamic, half transparent");
    s->set_fade(1.0f);
    s->set_cardWidth(170.0f);
    s.frames(2);
    matches_painting(s, "dynamic, resized");
    dil::set_dynamic_paint_caching(false);
}

// A container whose drawing changes every third frame -- two frames the same,
// then a change -- earned a cache each time it held still and threw it away
// at the next change, a copy of all of it every third frame (the containers
// around a scrolling list). After caches that were never replayed it waits
// twice as long each time, so it soon stops making them; what it draws is
// still what painting draws.
DIL_TEST(PaintCache, a_container_that_keeps_changing_stops_recording)
{
    dil::set_dynamic_paint_caching(true);
    dil::set_paint_caching(true);
    Screen<ui::PaintCacheTest> s(opts());
    s.frames(3);
    const unsigned long long r0 = recorded();
    for (int f = 0; f < 90; ++f)
    {
        if (f % 3 == 0)
            s->set_taps(f);
        s.frame();
    }
    const unsigned long long made = recorded() - r0;
    check(made <= 8, "recordings made in 90 frames of a change every third: " + std::to_string(made));
    matches_painting(s, "after the changes");
    dil::set_dynamic_paint_caching(false);
}
