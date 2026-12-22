// Drives DIL v11's static-subtree test screen,
// tests\runtime-platform\paint-cache-test.dil: dilc gave `card` a recording, the
// recording is replayed rather than painted, and what a replay puts in the
// draw list is exactly what painting would have -- vertices, indices, commands
// and clips -- however the card is moved, clipped, faded or resized, and
// whatever changes beside it.
//
//   tests\runtime-platform\screen-test.ps1 -Name paint-cache-test
//
// No window and no GL: the font atlas hands out texture 0, which is still a
// texture id a command carries. A system font is loaded so text has glyphs.
#include "paint-cache-test.dil.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

double g_now   = 0.0;
float  g_width = 400.0f;

void frame(ui::PaintCacheTest& s)
{
    g_now += 0.016;
    dil::set_frame_time(0.016f, g_now);
    dil::set_display(dil::Rect{ 0.0f, 0.0f, g_width, 600.0f });
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, g_width, 600.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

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
void matches_painting(ui::PaintCacheTest& s, const std::string& what)
{
    frame(s);
    const Snapshot cached = take();
    dil::set_paint_caching(false);
    frame(s);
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

int main()
{
    const char* const kFonts[] = { "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf" };
    dil::font::Face* face = dil::font::load_first(kFonts, 2);
    check(face != nullptr, "a system font to draw text with");
    dil::font::set_default(face, 14.0f);

    ui::PaintCacheTest s;

    // The first frame records; the ones after replay and record nothing.
    unsigned long long r0 = recorded(), p0 = replayed();
    frame(s);
    check(recorded() == r0 + 1, "the first frame records the card");
    r0 = recorded();
    frame(s);
    frame(s);
    check(recorded() == r0, "an unchanged card is not recorded again");
    check(replayed() >= p0 + 2, "an unchanged card is replayed");

    matches_painting(s, "at rest");

    // Something beside it changes: still replayed.
    r0 = recorded();
    s.set_taps(5);
    frame(s);
    check(recorded() == r0, "a change beside the card leaves its recording alone");
    matches_painting(s, "beside it changed");

    // Moved, as a scroll would move it: replayed at the new place, and clipped
    // by the viewport where it now reaches past it.
    for (float off : { -40.0f, 60.0f, -300.0f, 13.5f })
    {
        r0 = recorded();
        s.set_off(off);
        frame(s);
        check(recorded() == r0, "moved by " + std::to_string(off) + ": replayed, not recorded");
        matches_painting(s, "moved by " + std::to_string(off));
    }

    // Faded: drawn at another opacity, so recorded again.
    r0 = recorded();
    s.set_fade(0.5f);
    frame(s);
    check(recorded() == r0 + 1, "a new opacity records again");
    matches_painting(s, "half transparent");
    s.set_fade(1.0f);

    // Resized: its text wraps differently, so recorded again.
    r0 = recorded();
    s.set_cardWidth(150.0f);
    frame(s);
    check(recorded() == r0 + 1, "a new size records again");
    matches_painting(s, "narrower");

    // The fonts changed: recorded again.
    r0 = recorded();
    dil::font::set_default(face, 16.0f);
    frame(s);
    check(recorded() == r0 + 1, "a font change records again");
    matches_painting(s, "bigger text");

    // Written from outside, as the preview's inspector does.
    r0 = recorded();
    dil::invalidate_paint_caches();
    frame(s);
    check(recorded() == r0 + 1, "invalidate_paint_caches() records again");

    // Off: nothing recorded or replayed.
    dil::set_paint_caching(false);
    r0 = recorded();
    p0 = replayed();
    frame(s);
    check(recorded() == r0 && replayed() == p0, "with caching off the card is painted");
    dil::set_paint_caching(true);

    printf("%d/%d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
