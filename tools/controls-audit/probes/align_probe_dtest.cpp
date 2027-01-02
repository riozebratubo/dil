// Prints, for every control of align-probe.dil, its size and where its text
// sits. It asserts nothing: it is for reading, one style beside another
// (run-eight.ps1 puts them in a table).
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil align-probe.dil -Cpp align_probe_dtest.cpp [-Style neu]
#include "align-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::AlignProbe;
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
    o.width  = 1400.0f;
    o.height = 500.0f;
    o.scale  = 1.0f;
    return o;
}
struct Ink { int top = -1, bottom = -1, left = -1, right = -1; };
// The rows and columns of `r` that hold ink unlike its corner pixel's colour
// family: the letters, measured as drawn rather than as laid out.
void one(S& s, const char* id, const char* text, float mid_y, const char* inner)
{
    dil::Rect r = s.find(std::string("#") + id).rect();
    std::string sel = std::string("#") + id + " " + inner;
    dil::test::Found t = s.find(sel);
    if (!t.valid())
    {
        printf("PROBE %-9s h=%5.1f w=%6.1f offMid=%+5.1f  (no %s inside)\n", id + 2, r.h, r.w, r.y + r.h * 0.5f - mid_y, inner);
        return;
    }
    dil::Rect tr = t.rect();
    printf("PROBE %-9s h=%5.1f w=%6.1f offMid=%+5.1f  text: h=%4.1f mid=%+5.1f left=%5.1f px=%s ink=%s\n", id + 2, r.h, r.w,
           r.y + r.h * 0.5f - mid_y, tr.h, tr.y + tr.h * 0.5f - mid_y, tr.x - r.x, t.prop("pixelSize").c_str(),
           t.prop("color").c_str());
    (void)text;
}
} // namespace

DIL_TEST(Align, a_row_of_controls)
{
    S s(opts());
    s.frames(5);
    const float m1 = 100.0f, m2 = 260.0f;
    one(s, "c_label", "Hg0", m1, "text:'Hg0'");
    // A lone Label is the Text itself.
    {
        dil::Rect r = s.find("#c_label").rect();
        printf("PROBE %-9s h=%5.1f (the Label is its own text) px=%s ink=%s\n", "label", r.h,
               s.find("#c_label").prop("pixelSize").c_str(), s.find("#c_label").prop("color").c_str());
    }
    one(s, "c_button", "Hg1", m1, "text:'Hg1'");
    one(s, "c_flat", "Hg2", m1, "text:'Hg2'");
    one(s, "c_tool", "Hg3", m1, "text:'Hg3'");
    one(s, "c_field", "Hg4", m1, "TextInput");
    one(s, "c_combo", "Hg5", m1, "text:'Hg5'");
    one(s, "c_spin", "66", m1, "TextInput");
    one(s, "c_check", "Hg7", m1, "text:'Hg7'");
    one(s, "c_radio", "Hg8", m1, "text:'Hg8'");
    one(s, "c_switch", "Hg9", m1, "text:'Hg9'");
    one(s, "c_delay", "HgA", m1, "text:'HgA'");
    one(s, "c_seg", "HgB", m1, "text:'HgB'");
    printf("PROBE --\n");
    one(s, "d_field", "Hg4", m2, "TextInput");
    one(s, "d_combo", "Hg5", m2, "text:'Hg5'");
    one(s, "d_edit", "Hg6", m2, "TextInput");
    one(s, "d_spin", "66", m2, "TextInput");
    one(s, "d_auto", "Hg7", m2, "TextInput");
    one(s, "d_area", "Hg8", m2, "TextEdit");
    one(s, "d_item", "Hg9", m2, "text:'Hg9'");
    one(s, "d_checkd", "HgA", m2, "text:'HgA'");
    one(s, "d_swipe", "HgB", m2, "text:'HgB'");
    one(s, "d_menu", "HgC", m2, "text:'HgC'");
    one(s, "d_tab", "HgD", m2, "text:'HgD'");
    if (const char* path = getenv("DIL_PROBE_SHOT"))
        s.grab().matches(path);
}
