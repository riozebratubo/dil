// Controls review 2026-11-25 (pass 43): popups left to right and right to left,
// as pictures (POP_OUT=<dir>). A tool.
#include "pop-probe.dil.h"

#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_encode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

using dil::test::Bitmap;
using dil::test::Screen;

namespace p1125 {
using P = ui::Pop1125;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width = 1000.0f; o.height = 600.0f; o.scale = 1.0f;
    return o;
}

DIL_TEST(Pop1125, pictures)
{
    std::string dir = __FILE__;
    for (int up = 0; up < 4; ++up) dir = dir.substr(0, dir.find_last_of("/\\"));
    if (dil::font::Face* f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str()))
        dil::font::set_default(f, 16.0f);
    const char* names[] = { "combo", "menu", "submenu", "dialog", "msg", "tip", "drawer", "dialogRight" };
    const std::string was = dil::i18n::current_language();
    for (int k = 0; k < 8; ++k)
    {
        Bitmap g[2];
        for (int rtl = 0; rtl < 2; ++rtl)
        {
            dil::i18n::set_language(rtl ? "ar" : "");
            S s(opts());
            s.frames(5);
            s.call_with([k](P& p, const dil::Ctx& c) {
                switch (k) {
                case 0: p.fn_openCombo(c); break;
                case 1: case 2: p.fn_openMenu(c); break;
                case 3: case 7: p.fn_openDialog(c); break;
                case 4: p.fn_openMsg(c); break;
                case 5: p.fn_openTip(c); break;
                default: p.fn_openDrawer(c); break;
                }
            });
            s.advance(600);
            if (k == 2)
            {
                for (int i = 0; i < 4; ++i) { s.key(dil::keys::Key_Down); s.frames(2); }
                s.key(rtl ? dil::keys::Key_Left : dil::keys::Key_Right);
                s.advance(600);
            }
            if (k == 7) { s.key(dil::keys::Key_Tab); s.frames(3); s.key(dil::keys::Key_Right); s.frames(3); }
            s.advance(1500);
            g[rtl] = s.grab();
        }
        if (const char* out = getenv("POP_OUT"))
        {
            std::vector<uint8_t> img;
            img.insert(img.end(), g[0].rgba.begin(), g[0].rgba.end());
            img.insert(img.end(), g[1].rgba.begin(), g[1].rgba.end());
            std::vector<uint8_t> png = dil::encode_png(img.data(), g[0].w, g[0].h * 2);
            char path[512];
            snprintf(path, sizeof path, "%s/pop-%s.png", out, names[k]);
            if (FILE* f = fopen(path, "wb")) { fwrite(png.data(), 1, png.size(), f); fclose(f); }
        }
    }
    dil::i18n::set_language(was.c_str());
}
} // namespace p1125
