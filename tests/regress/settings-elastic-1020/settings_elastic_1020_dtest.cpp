// An app Settings elastic probe (2026-10-20). See settings-elastic-1020.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir settings-elastic-1020 -Dil settings-elastic-1020.dil -Cpp settings_elastic_1020_dtest.cpp -Style material2
#include "settings-elastic-1020.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

#include <string>

using dil::test::Screen;
using Probe = ui::SettingsElasticProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 800.0f;
    o.height = 380.0f;
    o.scale  = 1.0f;
    return o;
}

std::string num(float v) { return std::to_string(v); }

struct Trace
{
    float lo = 1e9f, hi = -1e9f;   // contentY seen
    float h_lo = 1e9f, h_hi = -1e9f;   // contentHeight seen
    std::string text;
    void note(Screen<Probe>& s)
    {
        const float y = (float)s->contentY();
        const float h = (float)s->contentH();
        lo   = fminf(lo, y);
        hi   = fmaxf(hi, y);
        h_lo = fminf(h_lo, h);
        h_hi = fmaxf(h_hi, h);
        char b[48];
        snprintf(b, sizeof b, " %.0f", y);
        text += b;
    }
};

// A finger from (x, y0) to (x, y1) in `steps` moves, one frame each, lifted
// at a continuing position; then 2 s of frames, traced.
Trace swipe(Screen<Probe>& s, float x, float y0, float y1, int steps)
{
    Trace t;
    s.press(0, x, y0);
    t.note(s);
    for (int i = 1; i <= steps; ++i)
    {
        s.move(0, x, y0 + (y1 - y0) * (float)i / (float)steps);
        t.note(s);
    }
    s.release(0, x, y1 + (y1 - y0) / (float)steps);
    t.text += " |";
    for (int i = 0; i < 120; ++i)
    {
        s.frame();
        t.note(s);
    }
    return t;
}

void check_rest(Screen<Probe>& s, const Trace& t, const std::string& what)
{
    const float max = fmaxf(0.0f, (float)s->contentH() - (float)s->viewH());
    const float y   = (float)s->contentY();
    printf("%s: max %.1f contentH %.1f..%.1f view %.1f\n  trace%s\n", what.c_str(), max, t.h_lo, t.h_hi,
           (float)s->viewH(), t.text.c_str());
    EXPECT2(t.h_lo == t.h_hi, what + ": contentHeight changed during the swipe " + num(t.h_lo) + ".." + num(t.h_hi));
    EXPECT2(y >= -0.5f && y <= max + 0.5f, what + ": rests inside its bounds: contentY " + num(y) + " max " + num(max));
    EXPECT2(!s->moving(), what + ": comes to rest");
}

} // namespace

// Throws in the middle, towards both ends, from several places along the row
// (blank, a switch, a spin box); every one must come to rest inside the bounds
// with the content's height unchanged.
DIL_TEST(SettingsElastic, swipes_come_to_rest_inside_the_bounds)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    printf("contentH %.1f viewH %.1f colH %.1f\n", (float)s->contentH(), (float)s->viewH(), (float)s->colH());

    for (float x : { 700.0f, 300.0f, 60.0f })
    {
        for (int steps : { 4, 8, 20 })
        {
            const std::string at = "x " + std::to_string((int)x) + " steps " + std::to_string(steps);
            Trace up = swipe(s, x, 330.0f, 150.0f, steps);
            check_rest(s, up, at + " up");
            Trace up2 = swipe(s, x, 330.0f, 150.0f, steps);
            check_rest(s, up2, at + " up again");
            Trace down = swipe(s, x, 150.0f, 330.0f, steps);
            check_rest(s, down, at + " down");
            Trace down2 = swipe(s, x, 150.0f, 330.0f, steps);
            check_rest(s, down2, at + " down again");
        }
    }
}

// contentY follows the finger during the drag, not only after the lift: the
// layout pass placed the moved content before tick(), which then saw nothing
// to bump the serial for, and every reader of contentY stood still.
DIL_TEST(SettingsElastic, content_y_follows_the_finger_while_dragging)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.press(0, 700.0f, 330.0f);
    s.move(0, 700.0f, 300.0f);   // past the threshold: the drag starts here
    float last = (float)s->contentY();
    for (int i = 1; i <= 6; ++i)
    {
        s.move(0, 700.0f, 300.0f - 20.0f * (float)i);
        const float y = (float)s->contentY();
        EXPECT2(y > last + 15.0f, "move " + std::to_string(i) + ": contentY " + num(y) + " after " + num(last));
        last = y;
    }
    s.release(0, 700.0f, 160.0f);
    s.settle();
}

// A quick pull at the start, lifted while still pulling: it springs back from
// where the finger left it and is never thrown further out (Android's canFling).
DIL_TEST(SettingsElastic, a_quick_pull_at_the_start_is_not_thrown_further_out)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.press(0, 700.0f, 150.0f);
    for (int i = 1; i <= 4; ++i)
        s.move(0, 700.0f, 150.0f + 45.0f * (float)i);
    const float held = (float)s->contentY();
    EXPECT2(held < -5.0f, "pulled past the start: contentY " + num(held));
    s.release(0, 700.0f, 375.0f);
    float lo = (float)s->contentY();
    for (int i = 0; i < 90; ++i)
    {
        s.frame();
        lo = fminf(lo, (float)s->contentY());
    }
    EXPECT2(lo >= held - 25.0f, "not thrown further out: lowest " + num(lo) + " held " + num(held));
    EXPECT2(fabsf((float)s->contentY()) < 0.5f, "sprang back: contentY " + num((float)s->contentY()));
}

// (Phone, 2026-10-20) Thrown into an end, the page bounced and came to rest
// at the end, but the screen kept showing it past the end -- a blank strip --
// until something else drew; with the dynamic paint cache off it did not. The
// paint check paints every replay afresh and records any difference, and the
// rested screen is compared with one drawn with no caches at all.
DIL_TEST(SettingsElastic, a_bounce_off_an_end_is_drawn_where_it_comes_to_rest)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    dil::set_paint_check(true);
    dil::clear_paint_mismatches();
    for (int steps : { 3, 4, 6 })
        for (int round = 0; round < 2; ++round)
        {
            const std::string at = "steps " + std::to_string(steps) + " round " + std::to_string(round);
            swipe(s, 700.0f, 150.0f, 330.0f, steps);   // back to the start
            swipe(s, 700.0f, 330.0f, 150.0f, steps);   // and thrown into the end
            s.settle();
            const size_t bad = dil::paint_mismatches().size();
            if (bad)
            {
                const dil::Item* it = dil::paint_mismatches()[0].item;
                printf("%s: %zu paint mismatches, first item %p frame %.1f,%.1f %.1fx%.1f kids %zu parent %p "
                       "cached %zu fresh %zu\n",
                       at.c_str(), bad, (const void*)it, it->frame.x, it->frame.y, it->frame.w, it->frame.h,
                       it->child_list() ? it->child_list()->size() : (size_t)0, (const void*)it->parent,
                       dil::paint_mismatches()[0].vtx_cached, dil::paint_mismatches()[0].vtx_fresh);
                size_t distinct = 0;
                const dil::Item* seen[8] = {};
                for (const dil::PaintMismatch& m : dil::paint_mismatches())
                {
                    bool known = false;
                    for (size_t i = 0; i < distinct; ++i)
                        known = known || seen[i] == m.item;
                    if (!known && distinct < 8)
                    {
                        seen[distinct++] = m.item;
                        printf("   item %p frame %.1f,%.1f %.1fx%.1f\n", (const void*)m.item, m.item->frame.x,
                               m.item->frame.y, m.item->frame.w, m.item->frame.h);
                    }
                }
            }
            EXPECT2(bad == 0, at + ": every replay draws what painting does: " + std::to_string(bad) + " differ");
            dil::clear_paint_mismatches();

            // Again with the check off -- under it the fresh drawing wins --
            // and the screen it rests on compared with an uncached one.
            dil::set_paint_check(false);
            swipe(s, 700.0f, 150.0f, 330.0f, steps);
            swipe(s, 700.0f, 330.0f, 150.0f, steps);
            s.settle();
            const dil::test::Bitmap kept = s.grab();
            dil::set_dynamic_paint_caching(false);
            s.frame();
            const dil::test::Bitmap fresh = s.grab();
            dil::set_dynamic_paint_caching(true);
            s.frame();
            EXPECT2(kept.rgba == fresh.rgba, at + ": the rested screen is the one drawn without caches");
            dil::set_paint_check(true);
        }
    dil::set_paint_check(false);
}

// Pulled past the start slowly and let go: it springs back to 0.
DIL_TEST(SettingsElastic, pulled_past_the_start_springs_back)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.press(0, 700.0f, 150.0f);
    for (int i = 1; i <= 20; ++i)
        s.move(0, 700.0f, 150.0f + 6.0f * (float)i);
    const float held = (float)s->contentY();
    EXPECT2(held < -5.0f, "pulled past the start: contentY " + num(held));
    s.idle(200);
    s.release(0, 700.0f, 270.0f);
    s.advance(1500);
    EXPECT2(fabsf((float)s->contentY()) < 0.5f, "sprang back: contentY " + num((float)s->contentY()));
}
