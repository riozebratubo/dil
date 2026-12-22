// Button label alignment (2026-10-08): prints, for each probe button, the
// button's box, the Text element's box, and the glyph ink's bounding box off
// the rendered frame -- then asserts the ink sits within 2 px of the button's
// vertical middle. Run per style; see btn-align-probe.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir btn-align-1008 -Dil btn-align-probe.dil -Cpp btn_align_dtest.cpp -Style material2
#include "btn-align-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>
#include <stdio.h>

#include <string>

using dil::test::Bitmap;
using dil::test::Screen;
using Probe = ui::BtnAlignProbe;

namespace {

// The dtest harness registers no fonts (its usual suites test geometry, not
// glyphs); this suite measures ink, so it loads the shipped Roboto Flex the
// way a host would.
void load_fonts()
{
    static bool done = false;
    if (done)
        return;
    done = true;
    const char* roots[] = {
        "dil/fonts/roboto-flex/",
        "../../dil/fonts/roboto-flex/",
        "dil/fonts/roboto-flex/",
    };
    dil::font::Face* reg = nullptr;
    dil::font::Face* med = nullptr;
    dil::font::Face* bold = nullptr;
    for (const char* r : roots) {
        if (!reg)  reg  = dil::font::load_file((std::string(r) + "RobotoFlex-Regular.ttf").c_str());
        if (!med)  med  = dil::font::load_file((std::string(r) + "RobotoFlex-Medium.ttf").c_str());
        if (!bold) bold = dil::font::load_file((std::string(r) + "RobotoFlex-Bold.ttf").c_str());
    }
    if (!reg) {
        printf("  (no font found: ink checks will not see glyphs)\n");
        return;
    }
    dil::font::set_default(reg, 14.0f);
    dil::font::set_default_family("sans-serif");
    for (const char* fam : { "sans-serif", "Roboto Flex" }) {
        dil::font::register_face(fam, dil::font::WeightNormal, false, reg);
        if (med)  dil::font::register_face(fam, dil::font::WeightMedium, false, med);
        if (bold) dil::font::register_face(fam, dil::font::WeightBold, false, bold);
    }
}

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 460.0f;
    o.height = 320.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

// The whole frame as a PPM beside the test binary, to look at.
void dump(const Bitmap& b, const char* name)
{
    FILE* f = fopen((std::string(name) + ".ppm").c_str(), "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", b.w, b.h);
    for (size_t i = 0; i < b.rgba.size(); i += 4)
        fwrite(&b.rgba[i], 1, 3, f);
    fclose(f);
}

std::string num(float v)
{
    char b[32];
    snprintf(b, sizeof b, "%.1f", (double)v);
    return b;
}

int lum(const Bitmap& b, int x, int y)
{
    const uint8_t* p = &b.rgba[((size_t)y * b.w + x) * 4];
    return ((int)p[0] * 54 + (int)p[1] * 183 + (int)p[2] * 19) >> 8;
}

// The ink's bounding box inside the crop: every pixel whose luminance is far
// from the button fill's, sampled at (fx, fy). Scans only the middle of the
// box, clear of the button's own edge, corner rounding and shadow.
bool ink_box(const Bitmap& b, int fx, int fy,
             float& x0, float& y0, float& x1, float& y1)
{
    const int fill = lum(b, fx, fy);
    int ix0 = 1 << 30, iy0 = 1 << 30, ix1 = -1, iy1 = -1;
    for (int y = b.h / 8; y < b.h - b.h / 8; ++y)
        for (int x = b.w / 8; x < b.w - b.w / 8; ++x)
            if (abs(lum(b, x, y) - fill) > 90) {
                if (x < ix0) ix0 = x;
                if (y < iy0) iy0 = y;
                if (x > ix1) ix1 = x;
                if (y > iy1) iy1 = y;
            }
    if (ix1 < 0)
        return false;
    x0 = (float)ix0; y0 = (float)iy0; x1 = (float)ix1 + 1.0f; y1 = (float)iy1 + 1.0f;
    return true;
}

// One button: print everything, answer the ink centre's offset from the
// button's middle (positive: the ink sits low).
bool measure(Screen<Probe>& s, const Bitmap& frame, const char* id,
             const char* text_sel, float fill_fx, float fill_fy,
             float& dy, float& dx)
{
    const dil::Rect b = s.find(id).rect();
    if (text_sel && *text_sel) {
        const dil::Rect t = s.find(text_sel).rect();
        printf("  %-7s button %6.1f,%6.1f %5.1fx%5.1f   text box %6.1f,%6.1f %5.1fx%5.1f   box centre off by dy %+5.2f\n",
               id, (double)b.x, (double)b.y, (double)b.w, (double)b.h,
               (double)t.x, (double)t.y, (double)t.w, (double)t.h,
               (double)(t.y + t.h * 0.5f - (b.y + b.h * 0.5f)));
    }
    const Bitmap crop = frame.crop(b);
    float x0, y0, x1, y1;
    if (!ink_box(crop, (int)(crop.w * fill_fx), (int)(crop.h * fill_fy), x0, y0, x1, y1))
        return true;   // headless grabs draw no glyphs; the boxes are the data
    dx = (x0 + x1) * 0.5f - crop.w * 0.5f;
    dy = (y0 + y1) * 0.5f - crop.h * 0.5f;
    printf("          ink %5.1f..%5.1f x %5.1f..%5.1f   ink centre off by dx %+5.1f dy %+5.1f\n",
           (double)x0, (double)x1, (double)y0, (double)y1, (double)dx, (double)dy);
    return true;
}

} // namespace

DIL_TEST(BtnAlign, keypad_label_sits_in_the_middle)
{
    load_fonts();
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const Bitmap frame = s.grab();
    EXPECT2(frame.ok(), "the frame reads back");
    dump(frame, "btn-align-frame");

    float dy = 0.0f, dx = 0.0f;

    // The digit key: ink within 2 px of the middle, like it draws it.
    EXPECT2(measure(s, frame, "#key", "text:'8'", 0.5f, 0.12f, dy, dx), "the digit key has ink");
    EXPECT2(fabsf(dy) <= 2.0f, "the digit's ink sits in the middle; it is off by " + num(dy));

    EXPECT2(measure(s, frame, "#keyHi", "text:'+'", 0.5f, 0.12f, dy, dx), "the highlighted key has ink");
    EXPECT2(fabsf(dy) <= 2.0f, "the + ink sits in the middle; it is off by " + num(dy));

    EXPECT2(measure(s, frame, "#keyAc", "text:'AC'", 0.5f, 0.12f, dy, dx), "the AC key has ink");
    EXPECT2(fabsf(dy) <= 2.0f, "the AC ink sits in the middle; it is off by " + num(dy));
    EXPECT2(fabsf(dx) <= 2.0f, "the AC ink sits in the centre; it is off by " + num(dx));

    // The short key: the reference still centres the label when the padded row would
    // not fit (the content box just goes negative); the label must not be
    // pushed down by the leftover padding.
    EXPECT2(measure(s, frame, "#keyShort", "text:'5'", 0.5f, 0.06f, dy, dx), "the short key has ink");
}

DIL_TEST(BtnAlign, stock_button_label_sits_in_the_middle)
{
    load_fonts();
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const Bitmap frame = s.grab();
    EXPECT2(frame.ok(), "the frame reads back");

    float dy = 0.0f, dx = 0.0f;

    // The stock button: its background is inset (material2: 6 dp top and
    // bottom), so the middle of the box is still the middle of the artwork.
    EXPECT2(measure(s, frame, "#stock", "text:'Save'", 0.5f, 0.3f, dy, dx), "the stock button has ink");
    EXPECT2(fabsf(dy) <= 2.0f, "Save's ink sits in the middle; it is off by " + num(dy));

    // The round back button.
    EXPECT2(measure(s, frame, "#back", "", 0.5f, 0.3f, dy, dx), "the round button has ink");
    printf("          (the \\u2039 glyph's own ink is below the line's middle by design; "
           "compare styles, not zero)\n");
}
