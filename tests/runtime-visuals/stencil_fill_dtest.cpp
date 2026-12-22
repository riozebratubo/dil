// Fills by stencil and cover (Shape.CurveRenderer, Canvas.FramebufferObject),
// read back from a real GL frame and compared with the same fills cut into
// triangles on the CPU: the same pixels but for the anti-aliased edge, both
// fill rules through a shape that crosses itself, under a scale, and one layer
// for each such fill. stencil-fill.dil has the screen.
//
//   .\tests\runtime-visuals\stencil-fill-dtest.ps1
#include "stencil-fill.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"

#include <stdlib.h>

#include <string>

using dil::test::Screen;
using Probe = ui::StencilFillProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 560.0f;
    o.scale  = 1.0f;
    o.dt     = 1.0f / 60.0f;
    return o;
}

// How much black is over the white at (x, y): 255 less the red.
int ink(const dil::test::Bitmap& bm, int x, int y)
{
    return 255 - bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4];
}

std::string at(int x, int y) { return "(" + std::to_string(x) + ", " + std::to_string(y) + ")"; }

struct Diff
{
    long ink_a = 0, ink_b = 0;
    int  off   = 0;   // pixels more than half a pixel's ink apart: away from the edge, none
};

Diff compare(const dil::test::Bitmap& bm, int x0, int y0, int w, int h, int dx, int dy)
{
    Diff d;
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x)
        {
            const int a = ink(bm, x, y), b = ink(bm, x + dx, y + dy);
            d.ink_a += a;
            d.ink_b += b;
            d.off += abs(a - b) > 128;
        }
    return d;
}

std::string says(const Diff& d)
{
    return "ink " + std::to_string(d.ink_a / 255) + " by stencil, " + std::to_string(d.ink_b / 255) +
           " cut into triangles; " + std::to_string(d.off) + " pixels apart";
}

size_t layers_for(int part)
{
    Screen<Probe> s(opts());
    (*s).set_part(part);
    s.settle();
    s.frame();
    return dil::draw_list().passes().size() - 1;   // pass 0 is the screen
}

} // namespace

DIL_TEST(StencilFill, odd_even_star_leaves_its_middle)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The pentagram's middle (100, 110 in it): empty odd-even, full nonzero.
    EXPECT2(ink(bm, 110, 120) < 30, "odd-even's middle at " + at(110, 120) + " is " + std::to_string(ink(bm, 110, 120)));
    EXPECT2(ink(bm, 110, 330) > 225, "nonzero's middle at " + at(110, 330) + " is " + std::to_string(ink(bm, 110, 330)));
    // A point: filled both ways.
    EXPECT2(ink(bm, 110, 40) > 225 && ink(bm, 110, 250) > 225, "the top point is filled");
    const Diff oe = compare(bm, 10, 10, 200, 200, 210, 0), nz = compare(bm, 10, 220, 200, 200, 210, 0);
    EXPECT2(oe.off <= 6 && labs(oe.ink_a - oe.ink_b) * 50 < oe.ink_b, "odd-even: " + says(oe));
    EXPECT2(nz.off <= 6 && labs(nz.ink_a - nz.ink_b) * 50 < nz.ink_b, "nonzero: " + says(nz));
}

DIL_TEST(StencilFill, scaled_as_the_cpu_fill_is)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    const Diff d = compare(bm, 440, 10, 200, 200, 0, 220);
    EXPECT2(d.off <= 8 && labs(d.ink_a - d.ink_b) * 50 < d.ink_b, "scaled twice: " + says(d));
    EXPECT2(ink(bm, 540, 120) < 30, "the scaled odd-even star's middle is empty");
}

DIL_TEST(StencilFill, canvas_as_the_cpu_fill_is)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    const Diff d = compare(bm, 10, 430, 120, 120, 210, 0);
    EXPECT2(d.off <= 6 && labs(d.ink_a - d.ink_b) * 50 < d.ink_b, "a 200-point Canvas circle: " + says(d));
    EXPECT2(ink(bm, 70, 490) > 225, "the circle's middle is filled");
}

DIL_TEST(StencilFill, a_layer_for_each)
{
    EXPECT2(layers_for(1) == 1, "a Shape.CurveRenderer fill drew " + std::to_string(layers_for(1)) +
                                    " layers; want its own");
    EXPECT2(layers_for(2) == 0, "an ordinary fill drew " + std::to_string(layers_for(2)) + " layers; want none");
    const size_t cv = layers_for(3);
    EXPECT2(cv >= 1, "the Canvas.FramebufferObject fill drew " + std::to_string(cv) + " layers; want one at least");
}
