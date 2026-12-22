// Controls review 2026-11-24d (pass 42): the text baseline of each control,
// from the pixels that change when the text is taken away. Prints; a tool.
#include "base-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include "dil/runtime/dil_encode.h"

using dil::test::Bitmap;
using dil::test::Screen;

namespace b1124d {

using S = Screen<ui::Base1124d>;

static const char* kNames[] = { "Label", "Button", "ButtonFlat", "ToolButton", "CheckBox", "RadioButton", "Switch",
                                "DelayButton", "TextField", "ComboBox", "ItemDelegate", "CheckDelegate", "SwipeDelegate",
                                "TabButton", "RoundButton", "TextArea", "MenuBarItem" };

static dil::font::Face* face()
{
    static dil::font::Face* f = nullptr;
    if (!f)
    {
        std::string dir = __FILE__;
        for (int up = 0; up < 4; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    return f;
}

static void one(float scale)
{
    if (face()) dil::font::set_default(face(), 16.0f * scale);
    dil::test::ScreenOptions o;
    o.width = 400; o.height = 1100; o.scale = scale;
    S s(o);
    s.frames(10); s.idle(2000); s.frames(10);
    const Bitmap with = s.grab();
    dil::Rect rc[17];
    for (int i = 0; i < 17; ++i) rc[i] = s.find("#b" + std::to_string(i)).rect();
    s->set_t("");
    s.frames(10); s.idle(2000); s.frames(10);
    const Bitmap none = s.grab();
    if (const char* out = getenv("BASE_OUT"))
        for (int k = 0; k < 2; ++k)
        {
            const Bitmap& bm = k ? none : with;
            std::vector<uint8_t> png = dil::encode_png(bm.rgba.data(), bm.w, bm.h);
            char path[512];
            snprintf(path, sizeof path, "%s/base-%s-%03d-%d.png", out, getenv("STATE_TAG") ? getenv("STATE_TAG") : "x", (int)(scale * 100), k);
            if (FILE* f = fopen(path, "wb")) { fwrite(png.data(), 1, png.size(), f); fclose(f); }
        }
    for (int i = 0; i < 17; ++i)
    {
        const int x0 = (int)rc[i].x, x1 = std::min(with.w, (int)(rc[i].x + rc[i].w));
        const int y0 = std::max(0, (int)rc[i].y - 4), y1 = std::min(with.h, (int)(rc[i].y + rc[i].h) + 4);
        int top = -1, bot = -1, left = 1 << 30, right = -1;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x)
            {
                const uint8_t* p = with.rgba.data() + ((size_t)y * with.w + x) * 4;
                const uint8_t* q = none.rgba.data() + ((size_t)y * none.w + x) * 4;
                if (abs(p[0] - q[0]) + abs(p[1] - q[1]) + abs(p[2] - q[2]) > 90)
                {
                    if (top < 0) top = y;
                    bot = y;
                    if (x < left) left = x;
                    if (x > right) right = x;
                }
            }
        const float mid = rc[i].y + rc[i].h * 0.5f;
        printf("L %.2f %-13s h=%.1f ink %d..%d (cap %d px) inkMid-controlMid=%+.1f px  left=%+.1f right=%+.1f\n", scale,
               kNames[i], rc[i].h / scale, top - (int)rc[i].y, bot - (int)rc[i].y, bot - top + 1,
               (top + bot + 1) * 0.5f - mid, left - rc[i].x, rc[i].x + rc[i].w - 1 - right);
    }
    fflush(stdout);
}

DIL_TEST(Base1124d, all)
{
    ui::Theme::set_dark(false);
    one(1.0f);
    one(1.5f);
    one(2.625f);
}

} // namespace b1124d
