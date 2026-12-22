// Checks dil::solid_color_at() (dil_draw.h): the colour a frame paints at a
// point, read back from the draw list -- what the Android host picks the
// status bar's black or white icons by when the window is edge to edge and
// a header reaches up under the bar.
//
//   tests\runtime-visuals\under-color-dtest.ps1
//
// Nothing is drawn: a draw list is filled on the CPU, as a screen would fill
// it, and asked. No font atlas is made, so the white texel is texture 0 at
// uv (0, 0), which is what every solid fill below is drawn with.
#include "dil/test/dil_test.h"

#include "dil/render/dil_draw.h"

#include <stdio.h>

namespace {

// 0xAABBGGRR, as the draw list takes colours.
constexpr uint32_t kWhite = 0xFFFFFFFFu;
constexpr uint32_t kTeal  = 0xFF888800u;   // r 0x00, g 0x88, b 0x88
constexpr uint32_t kRed   = 0xFF0000FFu;

void expect_color(uint32_t got, uint32_t want, int tol, const char* what)
{
    int worst = 0;
    for (int shift = 0; shift < 32; shift += 8)
    {
        const int d = (int)((got >> shift) & 0xFFu) - (int)((want >> shift) & 0xFFu);
        worst = d < 0 ? (-d > worst ? -d : worst) : (d > worst ? d : worst);
    }
    char msg[160];
    snprintf(msg, sizeof msg, "%s: got 0x%08X, want 0x%08X", what, (unsigned)got, (unsigned)want);
    EXPECT2(worst <= tol, msg);
}

void begin(dil::DrawList& dl) { dl.begin(dil::ClipRect{ 0.0f, 0.0f, 400.0f, 800.0f }); }

} // namespace

DIL_TEST(UnderColor, NothingDrawnIsWhatIsUnder)
{
    dil::DrawList dl;
    begin(dl);
    expect_color(dil::solid_color_at(dl, dil::Vec2(200.0f, 20.0f), kWhite), kWhite, 0, "empty list");
}

// The case the host is for: a teal header from the top edge down, over a
// white window. The status bar's band is the header's colour, not the window's.
DIL_TEST(UnderColor, HeaderUnderTheStatusBar)
{
    dil::DrawList dl;
    begin(dl);
    dl.add_rect_filled(dil::Vec2(0.0f, 0.0f), dil::Vec2(400.0f, 120.0f), kTeal);
    expect_color(dil::solid_color_at(dl, dil::Vec2(40.0f, 24.0f), kWhite), kTeal, 0, "left of the band");
    expect_color(dil::solid_color_at(dl, dil::Vec2(360.0f, 24.0f), kWhite), kTeal, 0, "right of the band");
    expect_color(dil::solid_color_at(dl, dil::Vec2(200.0f, 300.0f), kWhite), kWhite, 0, "below the header");
}

// Drawing order: what is drawn later is on top, also inside one command (the
// list merges fills with the same state), and a rounded shape is a fill too.
DIL_TEST(UnderColor, LaterFillsWin)
{
    dil::DrawList dl;
    begin(dl);
    dl.add_rect_filled(dil::Vec2(0.0f, 0.0f), dil::Vec2(400.0f, 120.0f), kTeal);
    dl.add_rect_filled(dil::Vec2(300.0f, 0.0f), dil::Vec2(400.0f, 60.0f), kRed);
    dl.add_rect_filled(dil::Vec2(0.0f, 0.0f), dil::Vec2(100.0f, 60.0f), kWhite, 12.0f);
    expect_color(dil::solid_color_at(dl, dil::Vec2(350.0f, 30.0f), kWhite), kRed, 0, "rect over the header");
    expect_color(dil::solid_color_at(dl, dil::Vec2(50.0f, 30.0f), kWhite), kWhite, 1, "rounded rect over the header");
    expect_color(dil::solid_color_at(dl, dil::Vec2(200.0f, 30.0f), kWhite), kTeal, 0, "the header between them");
}

// A translucent fill is blended once, even at a point on the diagonal its two
// triangles share.
DIL_TEST(UnderColor, TranslucentFillBlendsOnce)
{
    dil::DrawList dl;
    begin(dl);
    dl.add_rect_filled(dil::Vec2(0.0f, 0.0f), dil::Vec2(100.0f, 100.0f), 0x80000000u);
    expect_color(dil::solid_color_at(dl, dil::Vec2(30.0f, 70.0f), kWhite), 0xFF7F7F7Fu, 1, "off the diagonal");
    expect_color(dil::solid_color_at(dl, dil::Vec2(50.0f, 50.0f), kWhite), 0xFF7F7F7Fu, 1, "on the diagonal");
}

// Pictures and glyphs say nothing about their pixels; a fill clipped away
// from the point does not reach it.
DIL_TEST(UnderColor, PicturesAndClippedFillsArePassedOver)
{
    dil::DrawList dl;
    begin(dl);
    dl.add_rect_filled(dil::Vec2(0.0f, 0.0f), dil::Vec2(400.0f, 120.0f), kTeal);
    dl.add_image(7, dil::Vec2(0.0f, 0.0f), dil::Vec2(400.0f, 120.0f));
    dl.push_clip(dil::ClipRect{ 0.0f, 60.0f, 400.0f, 120.0f });
    dl.add_rect_filled(dil::Vec2(0.0f, 0.0f), dil::Vec2(400.0f, 120.0f), kRed);
    dl.pop_clip();
    expect_color(dil::solid_color_at(dl, dil::Vec2(200.0f, 24.0f), kWhite), kTeal, 0, "above the clip");
    expect_color(dil::solid_color_at(dl, dil::Vec2(200.0f, 90.0f), kWhite), kRed, 0, "inside the clip");
}

// A layer drawn straight back (group opacity) is looked into, at its opacity.
DIL_TEST(UnderColor, LayerDrawnBackAtItsOpacity)
{
    dil::DrawList dl;
    begin(dl);
    const int pass = dl.begin_layer(dil::ClipRect{ 0.0f, 0.0f, 400.0f, 120.0f });
    dl.add_rect_filled(dil::Vec2(0.0f, 0.0f), dil::Vec2(400.0f, 120.0f), kRed);
    dl.end_layer(pass, dil::EffectParams{}, 0.5f);
    expect_color(dil::solid_color_at(dl, dil::Vec2(200.0f, 24.0f), kWhite), 0xFF7F7FFFu, 1, "half red over white");
}
