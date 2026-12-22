// Box shadows worked out per pixel (dil/render/dil_box_shadow.cpp), read
// back from a real GL frame: RectangularShadow against recorded pixels,
// and the shadows a Rectangle's layer and a Canvas now draw without a layer
// against the layer blur they replace. box-shadow.dil has the screen.
//
//   .\tests\runtime-visuals\box-shadow-dtest.ps1
#include "box-shadow.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"

#include <stdlib.h>

#include <string>

using dil::test::Screen;
using Probe = ui::BoxShadowProbe;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 480.0f;
    o.scale  = 1.0f;   // px == dp, as the reference run ran at
    o.dt     = 1.0f / 60.0f;
    return o;
}

// How much black is over the white at (x, y): 255 less the red.
int ink(const dil::test::Bitmap& bm, int x, int y)
{
    if (!bm.ok() || x < 0 || y < 0 || x >= bm.w || y >= bm.h)
        return -1;
    return 255 - bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4];
}

std::string at(int x, int y) { return "(" + std::to_string(x) + ", " + std::to_string(y) + ")"; }

// The largest difference between the box at (x0, y0) and the one `dx`, `dy`
// away, and where it is.
int worst(const dil::test::Bitmap& bm, int x0, int y0, int w, int h, int dx, int dy, std::string& where)
{
    int most = 0;
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x)
        {
            const int d = abs(ink(bm, x, y) - ink(bm, x + dx, y + dy));
            if (d > most)
            {
                most  = d;
                where = at(x, y);
            }
        }
    return most;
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

DIL_TEST(BoxShadow, rectangular_shadow_matches_the_record)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The record (scale 1): the alpha of the
    // shadow across its middle row, down its middle column and along a line
    // through the top-left corner.
    struct Want
    {
        int x, y, ref;
    };
    const Want want[] = {
        { 52, 108, 14 },  { 56, 108, 46 },  { 60, 108, 102 }, { 64, 108, 169 }, { 68, 108, 220 }, { 72, 108, 245 },
        { 126, 52, 7 },   { 126, 56, 27 },  { 126, 60, 71 },  { 126, 64, 136 }, { 126, 68, 198 }, { 126, 72, 236 },
        { 62, 64, 21 },   { 65, 67, 62 },   { 68, 70, 127 },  { 71, 73, 193 },  { 74, 76, 234 },
    };
    for (const Want& w : want)
    {
        const int got = ink(bm, w.x, w.y);
        EXPECT2(abs(got - w.ref) <= 4,
                "RectangularShadow at " + at(w.x, w.y) + " is " + std::to_string(got) + "; it draws " +
                    std::to_string(w.ref));
    }
}

DIL_TEST(BoxShadow, layer_shadow_looks_as_the_layer_did)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The shadow is there: below the box, offset 6 down.
    EXPECT2(ink(bm, 310, 104) > 60, "below the Layer.Shadow box at (310, 104): " + std::to_string(ink(bm, 310, 104)));
    std::string where;
    const int d = worst(bm, 236, 16, 150, 112, 160, 0, where);
    EXPECT2(d <= 6, "Layer.Shadow without its layer differs from the layer's by " + std::to_string(d) + " at " + where);
    // shadowBlur 0.5 is a sigma of about 3 px (multi_blur_radius(), fitted to
    // the reference's): both are now within a level or two of the exact Gaussian there.
    const int m = worst(bm, 236, 136, 150, 112, 160, 0, where);
    EXPECT2(m <= 6, "MultiEffect's shadow without its layer differs from the layer's by " + std::to_string(m) +
                        " at " + where);
    // A small Layer.Shadow, radius 6: it differed by 15 when the per-pixel
    // shader took six rows over two sigma and the blur stopped at two sigma.
    const int r6 = worst(bm, 535, 160, 90, 70, 0, 80, where);
    EXPECT2(r6 <= 6, "Layer.Shadow radius 6 without its layer differs from the layer's by " + std::to_string(r6) +
                         " at " + where);
}

DIL_TEST(BoxShadow, canvas_shadow_blur_zero_is_hard)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The shadow alone, below the rectangle: x 555..605, y 370..375. Its edge
    // is a pixel boundary, so a hard shadow is all or nothing either side; a
    // floor of half a pixel of blur put 35 and 219 on the two pixels there.
    EXPECT2(ink(bm, 604, 372) >= 250, "inside the shadow's right edge: " + std::to_string(ink(bm, 604, 372)));
    EXPECT2(ink(bm, 605, 372) <= 5, "just outside it: " + std::to_string(ink(bm, 605, 372)));
    EXPECT2(ink(bm, 580, 374) >= 250, "inside its bottom edge: " + std::to_string(ink(bm, 580, 374)));
    EXPECT2(ink(bm, 580, 375) <= 5, "just below it: " + std::to_string(ink(bm, 580, 375)));
}

DIL_TEST(BoxShadow, canvas_shadow_looks_as_the_layer_did)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    EXPECT2(ink(bm, 130, 386) > 60, "below the Canvas's rectangle at (130, 386): " + std::to_string(ink(bm, 130, 386)));
    std::string where;
    const int d = worst(bm, 50, 290, 180, 140, 260, 0, where);
    EXPECT2(d <= 6, "Canvas shadowBlur on fillRect differs from the layer's by " + std::to_string(d) + " at " + where);
}

DIL_TEST(BoxShadow, only_what_needs_a_layer_gets_one)
{
    EXPECT2(layers_for(1) == 0, "Layer.Shadow on a plain Rectangle drew " + std::to_string(layers_for(1)) +
                                    " layers; want none");
    EXPECT2(layers_for(2) == 1, "the same at opacity 0.999 drew " + std::to_string(layers_for(2)) + " layers; want 1");
    EXPECT2(layers_for(3) == 0, "a shadow-only MultiEffect drew " + std::to_string(layers_for(3)) + " layers; want none");
    EXPECT2(layers_for(6) == 1, "a Rectangle with a child past its edge drew " + std::to_string(layers_for(6)) +
                                    " layers; want 1");
    EXPECT2(layers_for(4) < layers_for(5), "Canvas fillRect's shadow drew " + std::to_string(layers_for(4)) +
                                               " layers, a path's " + std::to_string(layers_for(5)) +
                                               "; want one fewer");
}
