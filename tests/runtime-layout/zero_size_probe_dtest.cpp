// Row, Column, Grid and Flow leave out a child with no width or no height, as
// the positioners do (DIL review 2026-10-24). Before, such a child took its
// spacing in a Row or Column and a whole cell in a Grid, so a section collapsed
// to height: 0 left a gap. Every number here is what lays out for the
// same screen.
//
//   .\tests\runtime-layout\zero-size-dtest.ps1
#include "zero-size-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using Probe = ui::ZeroSizeProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

std::string num(float v) { return std::to_string(v); }

// `id`'s place inside `in`, against the reference's.
void at(Screen<Probe>& s, const char* id, const char* in, float x, float y)
{
    const dil::Rect r = s.find(std::string("#") + id).rect();
    const dil::Rect p = s.find(std::string("#") + in).rect();
    EXPECT2(r.x - p.x == x && r.y - p.y == y, std::string(id) + " is at (" + num(r.x - p.x) + ", " +
                                                  num(r.y - p.y) + ") in " + in + "; it puts it at (" +
                                                  num(x) + ", " + num(y) + ")");
}

void size(Screen<Probe>& s, const char* id, float w, float h)
{
    const dil::Rect r = s.find(std::string("#") + id).rect();
    EXPECT2(r.w == w && r.h == h, std::string(id) + " is " + num(r.w) + " x " + num(r.h) + "; expected " +
                                      num(w) + " x " + num(h));
}

} // namespace

DIL_TEST(ZeroSize, a_child_with_no_width_or_height_takes_no_place)
{
    Screen<Probe> s(opts());
    s.settle();
    at(s, "c3", "col", 0, 30);
    size(s, "col", 30, 50);
    at(s, "r2", "row", 0, 0);
    size(s, "row", 10, 10);
    at(s, "g2", "grid", 0, 0);
    at(s, "g3", "grid", 20, 0);
    size(s, "grid", 30, 10);
    at(s, "f2", "flow", 0, 0);
}

DIL_TEST(ZeroSize, a_section_collapsed_to_no_height_leaves_no_gap)
{
    Screen<Probe> s(opts());
    s.settle();
    at(s, "z3", "fold", 0, 60);
    s.call(&Probe::fn_close);
    s.settle();
    at(s, "z3", "fold", 0, 30);
    size(s, "fold", 30, 50);
}
