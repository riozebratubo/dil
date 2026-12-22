// Controls review 2026-11-24c (pass 41): bare controls at fractional display
// scales -- is what they draw as symmetric as at 100%? Prints; a tool.
//   SCALE_OUT=<dir> writes each page as a PNG.
#include "scale-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_encode.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Bitmap;
using dil::test::Screen;

namespace s1124c {

using P = ui::Scale1124c;
using S = Screen<P>;

static const char* kRows[] = { "CheckBox", "Radio", "RadioOn", "Switch", "SwitchOn", "Slider", "RangeSlider",
                               "ProgressBar", "Button", "TextField", "Frame", "RoundButton", "SpinBox",
                               "PageIndicator", "Dial", "GroupBox", "DelayButton", "CheckBoxOn", "ButtonHigh",
                               "ComboBox" };
static const int kRowCount = (int)(sizeof kRows / sizeof kRows[0]);

static dil::font::Face* face()
{
    static bool             tried = false;
    static dil::font::Face* f     = nullptr;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    return f;
}

static const uint8_t* px(const Bitmap& b, int x, int y) { return b.rgba.data() + ((size_t)y * b.w + x) * 4; }

static bool ink(const uint8_t* p) { return p[0] < 253 || p[1] < 253 || p[2] < 253; }

static int apart(const uint8_t* p, const uint8_t* q)
{
    int m = 0;
    for (int c = 0; c < 3; ++c)
    {
        const int d = abs((int)p[c] - (int)q[c]);
        if (d > m) m = d;
    }
    return m;
}

static void one_scale(float scale)
{
    if (face())
        dil::font::set_default(face(), 16.0f * scale);
    dil::test::ScreenOptions o;
    o.width  = 660.0f;
    o.height = (float)(20 + kRowCount * 70 + 10);
    o.scale  = scale;
    S s(o);
    s.frames(10);
    s.idle(3000);
    s.frames(10);
    const Bitmap b = s.grab();
    if (const char* out = getenv("SCALE_OUT"))
    {
        std::vector<uint8_t> png = dil::encode_png(b.rgba.data(), b.w, b.h);
        char path[512];
        snprintf(path, sizeof path, "%s/scale-%s-%03d.png", out, getenv("SCALE_TAG") ? getenv("SCALE_TAG") : "x",
                 (int)(scale * 100 + 0.5f));
        if (FILE* f = fopen(path, "wb"))
        {
            fwrite(png.data(), 1, png.size(), f);
            fclose(f);
        }
    }
    for (int r = 0; r < kRowCount; ++r)
        for (int k = 0; k < 4; ++k)
        {
            const int cx0 = (int)floorf((20 + k * 150 + k) * scale), cy0 = (int)floorf((20 + r * 70 + k) * scale);
            const int cx1 = std::min(b.w, (int)ceilf((20 + k * 150 + k + 150) * scale));
            const int cy1 = std::min(b.h, (int)ceilf((20 + r * 70 + k + 70) * scale));
            int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
            for (int y = cy0; y < cy1; ++y)
                for (int x = cx0; x < cx1; ++x)
                    if (ink(px(b, x, y)))
                    {
                        if (x < x0) x0 = x;
                        if (x > x1) x1 = x;
                        if (y < y0) y0 = y;
                        if (y > y1) y1 = y;
                    }
            if (x1 < 0)
            {
                printf("S %.2f %-13s k=%d NOINK\n", scale, kRows[r], k);
                continue;
            }
            int ha = 0, va = 0, hmax = 0, vmax = 0;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                {
                    const int dh = apart(px(b, x, y), px(b, x0 + x1 - x, y));
                    const int dv = apart(px(b, x, y), px(b, x, y0 + y1 - y));
                    if (dh > 40) ++ha;
                    if (dv > 40) ++va;
                    if (dh > hmax) hmax = dh;
                    if (dv > vmax) vmax = dv;
                }
            const int my = (y0 + y1) / 2, mx = (x0 + x1) / 2;
            // Sub-pixel place of the item's corner (the dp the page wrote, times the scale).
            const float fx = (20 + k * 150 + k + 30) * scale, fy = (20 + r * 70 + k + 10) * scale;
            printf("S %.2f %-13s k=%d at=%.2f,%.2f ink=%d,%d %dx%d h=%d(%d) v=%d(%d)", scale, kRows[r], k,
                   fx - floorf(fx), fy - floorf(fy), x0 - (int)floorf(fx), y0 - (int)floorf(fy), x1 - x0 + 1,
                   y1 - y0 + 1, ha / 2, hmax, va / 2, vmax);
            printf(" L=%d,%d,%d R=%d,%d,%d T=%d,%d,%d B=%d,%d,%d\n", px(b, x0, my)[1], px(b, x0 + 1, my)[1],
                   px(b, x0 + 2, my)[1], px(b, x1, my)[1], px(b, x1 - 1, my)[1], px(b, x1 - 2, my)[1],
                   px(b, mx, y0)[1], px(b, mx, y0 + 1)[1], px(b, mx, y0 + 2)[1], px(b, mx, y1)[1],
                   px(b, mx, y1 - 1)[1], px(b, mx, y1 - 2)[1]);
        }
    fflush(stdout);
}

DIL_TEST(Scale1124c, all)
{
    const float scales[] = { 1.0f, 1.25f, 1.5f, 1.75f, 2.0f, 2.625f, 3.0f };
    for (float sc : scales)
        one_scale(sc);
}

} // namespace s1124c
