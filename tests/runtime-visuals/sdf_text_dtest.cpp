// Distance-field text (renderType: Text.DilRendering), read back from a real
// GL frame: sharp edges under a scale where the ordinary glyphs blur, about
// the same ink at the size it is drawn at, and a faux bold that is heavier.
// sdf-text.dil has the screen.
//
//   .\tests\runtime-visuals\sdf-text-dtest.ps1
#include "sdf-text.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"
#include "tests/regress/dtest_bundle.h"

#include <string>

using dil::test::Screen;
using Probe = ui::SdfTextProbe;

namespace {

// A face of its own: with none, text draws nothing headless. Arial alone,
// with no bold registered, so font.bold is the faux bold.
void use_face()
{
    const char* const kFonts[] = { "C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/segoeui.ttf",
                                   "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                   "/System/Library/Fonts/Supplemental/Arial.ttf" };
    static dil::font::Face* face = dil::font::load_first(kFonts, 4);
    EXPECT2(face != nullptr, "a system font to draw text with");
    dil::font::set_default(face, 16.0f);
}

dil::test::ScreenOptions opts()
{
    use_face();
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 480.0f;
    o.scale  = 1.0f;
    o.dt     = 1.0f / 60.0f;
    return o;
}

// How much black is over the white at (x, y): 255 less the red.
int ink(const dil::test::Bitmap& bm, int x, int y)
{
    return 255 - bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4];
}

// The pixels of a box neither paper nor ink: how much of the box is edge.
int soft(const dil::test::Bitmap& bm, int x0, int y0, int w, int h)
{
    int n = 0;
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x)
        {
            const int v = ink(bm, x, y);
            n += v > 40 && v < 215;
        }
    return n;
}

long total(const dil::test::Bitmap& bm, int x0, int y0, int w, int h)
{
    long n = 0;
    for (int y = y0; y < y0 + h; ++y)
        for (int x = x0; x < x0 + w; ++x)
            n += ink(bm, x, y);
    return n;
}

} // namespace

// Its default face (and app font) goes back when the suite ends: the probes after it in
// tests\regress\dtest-run.ps1's bundle start with none, as in an exe of their own.
DIL_TEST_SUITE_HOOKS(SdfText, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

DIL_TEST(SdfText, sharp_under_a_scale)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // "Il" at 12 px times six: about 72 px tall, 40 wide.
    const long plain_ink = total(bm, 20, 20, 120, 80), sdf_ink = total(bm, 320, 20, 120, 80);
    VERIFY2(plain_ink > 255 * 300 && sdf_ink > 255 * 300,
            "both draw ink: " + std::to_string(plain_ink / 255) + " and " + std::to_string(sdf_ink / 255));
    const int plain = soft(bm, 20, 20, 120, 80), sdf = soft(bm, 320, 20, 120, 80);
    EXPECT2(sdf * 3 < plain, "pixels on the edge, scaled six times: distance field " + std::to_string(sdf) +
                                 ", ordinary " + std::to_string(plain) + "; want under a third");
}

DIL_TEST(SdfText, about_the_same_ink_where_the_text_is)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    const long plain = total(bm, 10, 195, 400, 40), sdf = total(bm, 10, 245, 400, 40);
    EXPECT2(sdf > plain * 7 / 10 && sdf < plain * 13 / 10,
            "ink of a 24 px line: distance field " + std::to_string(sdf / 255) + ", ordinary " +
                std::to_string(plain / 255) + "; want within 30%");
    // Where the line is: the same columns have ink.
    int first_plain = -1, first_sdf = -1, last_plain = -1, last_sdf = -1;
    for (int x = 10; x < 410; ++x)
    {
        long a = 0, b = 0;
        for (int y = 0; y < 40; ++y)
        {
            a += ink(bm, x, 195 + y);
            b += ink(bm, x, 245 + y);
        }
        if (a > 255)
        {
            if (first_plain < 0) first_plain = x;
            last_plain = x;
        }
        if (b > 255)
        {
            if (first_sdf < 0) first_sdf = x;
            last_sdf = x;
        }
    }
    EXPECT2(abs(first_plain - first_sdf) <= 2 && abs(last_plain - last_sdf) <= 3,
            "the line runs x " + std::to_string(first_plain) + ".." + std::to_string(last_plain) +
                " ordinary and " + std::to_string(first_sdf) + ".." + std::to_string(last_sdf) +
                " as a distance field");
}

DIL_TEST(SdfText, faux_bold_is_heavier)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    const long regular = total(bm, 10, 245, 420, 40), bold = total(bm, 10, 315, 420, 40);
    EXPECT2(bold > regular * 11 / 10, "ink of the faux bold line " + std::to_string(bold / 255) +
                                          ", regular " + std::to_string(regular / 255) + "; want more");
}

DIL_TEST(SdfText, needs_no_layer)
{
    Screen<Probe> s(opts());
    s.settle();
    s.frame();
    EXPECT2(dil::draw_list().passes().size() == 1,
            "the screen drew " + std::to_string(dil::draw_list().passes().size() - 1) + " layers; want none");
}
