// Counts, inside each control of tint-probe.dil, the pixels of the green and
// the magenta the screen gave it. It asserts nothing: a 0 is a style that
// does not draw the colour it was handed.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil tint-probe.dil -Cpp tint_probe_dtest.cpp [-Style neu]
#include "tint-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::TintProbe;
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
    o.width  = 900.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    return o;
}
} // namespace

DIL_TEST(Tint, colours_handed_in)
{
    S s(opts());
    s.frames(5);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusField(c); });
    const char* dir  = getenv("DIL_PROBE_SHOTS");
    const char* ids[] = {"t_button", "t_flat", "t_bg", "t_outline", "t_disabled", "t_slider", "t_progress", "t_busy",
                         "t_busyAccent", "t_switch", "t_spin", "t_combo", "t_tumbler", "t_tabs", "t_dots", "tf", "ta",
                         "t_place", "t_item", "t_checkd", "t_label"};
    // The rects, for tint_count.py to count in the picture.
    for (const char* id : ids)
    {
        dil::Rect r = s.find(std::string("#") + id).rect();
        printf("PROBE rect %s %d %d %d %d\n", id, (int)r.x, (int)r.y, (int)(r.w + 0.5f), (int)(r.h + 0.5f));
    }
    if (dir)
        s.grab().matches(std::string(dir) + "/tint-field.png");
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_focusArea(c); });
    if (dir)
        s.grab().matches(std::string(dir) + "/tint-area.png");
}
