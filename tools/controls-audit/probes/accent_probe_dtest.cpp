// Counts, control by control, how much of accent-probe.dil's pink accent (then
// orange, after it is changed while running) shows in each control written
// inside an element that sets `Material.accent`. It asserts nothing.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil accent-probe.dil -Cpp accent_probe_dtest.cpp [-Style neu]
//   DIL_PROBE_SHOT=<file.png> with -TestArgs '-update-goldens' keeps a picture.
#include "accent-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::AccentProbe;
using S = Screen<P>;

namespace {
dil::test::ScreenOptions opts()
{
    static bool tried = false;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)   // tools/controls-audit/probes/x.cpp -> the root
            dir = dir.substr(0, dir.find_last_of("/\\"));
        if (dil::font::Face* f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str()))
            dil::font::set_default(f, 16.0f);
    }
    dil::test::ScreenOptions o;
    o.width  = 1100.0f;
    o.height = 1000.0f;
    o.scale  = 1.0f;
    return o;
}
#define CALL(expr) s.call_with([&](P& p, const dil::Ctx& c) { p.expr; })

// Pixels of `b` whose hue is within 14 degrees of `hue` and that are strongly
// coloured (pink 330, orange 26).
int hued(const dil::test::Bitmap& b, float hue)
{
    int n = 0;
    for (int i = 0; i < b.w * b.h; ++i)
    {
        const float r = b.rgba[i * 4] / 255.0f, g = b.rgba[i * 4 + 1] / 255.0f, bl = b.rgba[i * 4 + 2] / 255.0f;
        const float mx = fmaxf(r, fmaxf(g, bl)), mn = fminf(r, fminf(g, bl)), d = mx - mn;
        if (d < 0.35f || mx < 0.35f)
            continue;
        float h = mx == r ? fmodf((g - bl) / d, 6.0f) : mx == g ? (bl - r) / d + 2.0f : (r - g) / d + 4.0f;
        h *= 60.0f;
        if (h < 0.0f)
            h += 360.0f;
        float off = fabsf(h - hue);
        if (off > 180.0f)
            off = 360.0f - off;
        if (off <= 14.0f)
            ++n;
    }
    return n;
}
// Strongly coloured pixels of any hue: how much accent a control shows at all.
int coloured(const dil::test::Bitmap& b)
{
    int n = 0;
    for (int i = 0; i < b.w * b.h; ++i)
    {
        const int r = b.rgba[i * 4], g = b.rgba[i * 4 + 1], bl = b.rgba[i * 4 + 2];
        const int mx = r > g ? (r > bl ? r : bl) : (g > bl ? g : bl), mn = r < g ? (r < bl ? r : bl) : (g < bl ? g : bl);
        if (mx - mn >= 70)
            ++n;
    }
    return n;
}
const char* const kNames[] = {"high", "flat", "checked", "check", "radio", "switch", "slider", "range", "bar", "busy",
                              "dial", "spin", "field", "tabs", "seg", "dots", "row", "item", "nav", "date", "round",
                              "tum", "combo"};
void table(S& s, const char* when, float hue)
{
    dil::test::Bitmap all = s.grab();
    for (const char* n : kNames)
    {
        const std::string p = std::string("#p_") + n, t = std::string("#t_") + n;
        const dil::test::Bitmap pb = all.crop(s.find(p).rect()), tb = all.crop(s.find(t).rect());
        printf("PROBE %-14s %-8s plain: coloured %5d, this hue %5d | under the accent: coloured %5d, this hue %5d\n", when, n,
               coloured(pb), hued(pb, hue), coloured(tb), hued(tb, hue));
    }
}
void shot(S& s, const char* tag)
{
    if (const char* f = getenv("DIL_PROBE_SHOT"))
    {
        std::string path = f;
        const size_t dot = path.rfind('.');
        path.insert(dot == std::string::npos ? path.size() : dot, tag);
        s.grab().matches(path);
    }
}
} // namespace

DIL_TEST(Accent, inherited)
{
    S s(opts());
    s.frames(5);
    ui::Theme::set_dark(false);
    s.frames(5);
    s.advance(400);
    table(s, "pink", 330.0f);
    shot(s, "");
    {
        dil::test::Bitmap all = s.grab();
        for (const char* n : {"check", "switch", "slider", "high", "bar", "busy"})
        {
            const dil::test::Bitmap b = all.crop(s.find(std::string("#d_") + n).rect());
            printf("PROBE accent written on the control itself: %-7s coloured %5d, pink %5d\n", n, coloured(b), hued(b, 330.0f));
        }
    }
    CALL(fn_rebrand(c));
    s.frames(5);
    s.advance(400);
    table(s, "then orange", 26.0f);
    printf("PROBE pink left anywhere after the change to orange: %d\n", hued(s.grab(), 330.0f));

    CALL(fn_openPopups(c));
    s.advance(600);
    s.frames(3);
    dil::test::Bitmap all = s.grab();
    dil::test::Bitmap d   = all.crop(s.find("#t_dialog").rect());
    printf("PROBE dialog written inside the accent: coloured %d, orange %d\n", coloured(d), hued(d, 26.0f));
    shot(s, "-dialog");
}

DIL_TEST(Accent, menu)
{
    S s(opts());
    s.frames(5);
    ui::Theme::set_dark(false);
    s.frames(5);
    CALL(fn_openMenu(c));
    s.advance(600);
    s.frames(3);
    dil::test::Bitmap all = s.grab();
    dil::test::Bitmap d   = all.crop(s.find("#t_menuItem").rect());
    printf("PROBE menu item written inside the accent: coloured %d, pink %d\n", coloured(d), hued(d, 330.0f));
}
