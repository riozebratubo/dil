// The outlined TextField's label gap (outline-gap-probe.dil), reported
// 2026-12-20 on an app's new profile screen under materialp:
// - Tab out of an empty field and its outline drew a small gap at the top;
// - focus it again and the floating label drew across the outline, no gap.
// A field taken round focus -> Tab away -> focus again must draw as it did
// the first time each way: unfocused as it started, focused as when first
// focused.
//
// OUTLINE_GAP_OUT=<folder> also writes the four pictures there as PNGs.
//
//   .\tests\controls-core\outline-gap-dtest.ps1 -Style materialp
#include "outline-gap-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_encode.h"
#include "dil/runtime/dil_keycodes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Bitmap;
using dil::test::Screen;

namespace {
void save_all() { dtest_bundle::save_fonts(); }
void restore_all() { dtest_bundle::restore_fonts(); }
} // namespace

DIL_TEST_SUITE_HOOKS(OutlineGap, save_all, restore_all, nullptr, nullptr);

namespace outline_gap {

using P = ui::OutlineGap;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool             tried = false;
    static dil::font::Face* face  = nullptr;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    if (face)
        dil::font::set_default(face, 16.0f);
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 240.0f;
    o.scale  = 1.0f;
    return o;
}

// The field's top edge and the room its floating label rides up into: the
// strip from 12 px above the field to 4 px into it, which the caret (blinking,
// so a focused field never settles) stays out of. A second past the label's
// 300 ms float is enough.
static Bitmap shot(S& s, const char* name)
{
    s.advance(1000);
    dil::Rect r = s.find("#f1").rect();
    r.y -= 12;
    r.h = 16;
    const Bitmap b = s.grab().crop(r);
    if (const char* out = getenv("OUTLINE_GAP_OUT"))
    {
        const std::vector<uint8_t> png = dil::encode_png(b.rgba.data(), b.w, b.h);
        const std::string          path = std::string(out) + "/" + name + ".png";
        if (FILE* f = fopen(path.c_str(), "wb"))
        {
            fwrite(png.data(), 1, png.size(), f);
            fclose(f);
        }
    }
    return b;
}

static int differing(const Bitmap& a, const Bitmap& b)
{
    if (!a.ok() || !b.ok() || a.w != b.w || a.h != b.h)
        return -1;
    int n = 0;
    for (size_t i = 0; i < a.rgba.size(); i += 4)
        if (a.rgba[i] != b.rgba[i] || a.rgba[i + 1] != b.rgba[i + 1] || a.rgba[i + 2] != b.rgba[i + 2] ||
            a.rgba[i + 3] != b.rgba[i + 3])
            ++n;
    return n;
}

} // namespace outline_gap

using namespace outline_gap;

DIL_TEST(OutlineGap, focus_round_trip_draws_as_before)
{
    S s(opts());
    const Bitmap idle1 = shot(s, "1-idle");

    s.tap("#f1");
    const Bitmap focus1 = shot(s, "2-focused");
    DIL_EXPECT(differing(idle1, focus1) > 0);

    s.key(dil::keys::Key_Tab);
    const Bitmap idle2 = shot(s, "3-tabbed-away");

    s.tap("#f1");
    const Bitmap focus2 = shot(s, "4-focused-again");

    char msg[160];
    snprintf(msg, sizeof msg, "tabbed away: %d px differ from the field before it was focused",
             differing(idle1, idle2));
    DIL_EXPECT2(differing(idle1, idle2) == 0, msg);
    snprintf(msg, sizeof msg, "focused again: %d px differ from the first focus", differing(focus1, focus2));
    DIL_EXPECT2(differing(focus1, focus2) == 0, msg);
}

// A ComboBox under a resting mouse looks hovered (reported 2026-12-20 on
// An app, material2: no hover look at all).
DIL_TEST(OutlineGap, combo_shows_hover)
{
    S s(opts());
    s.hover(390, 230);
    s.advance(500);
    const dil::Rect r    = s.find("#combo").rect();
    const Bitmap    away = s.grab().crop(r);
    s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.advance(500);
    DIL_EXPECT_COMPARE(s.find("#combo").prop("hovered"), std::string("true"));
    const Bitmap over = s.grab().crop(r);
    if (const char* out = getenv("OUTLINE_GAP_OUT"))
        for (const auto& [name, b] : { std::pair<const char*, const Bitmap*>{ "combo-away", &away },
                                       std::pair<const char*, const Bitmap*>{ "combo-hover", &over } })
        {
            const std::vector<uint8_t> png  = dil::encode_png(b->rgba.data(), b->w, b->h);
            const std::string          path = std::string(out) + "/" + name + ".png";
            if (FILE* f = fopen(path.c_str(), "wb"))
            {
                fwrite(png.data(), 1, png.size(), f);
                fclose(f);
            }
        }
    char msg[120];
    snprintf(msg, sizeof msg, "hovered: %d px differ from the combo with the pointer away", differing(away, over));
    DIL_EXPECT2(differing(away, over) > 0, msg);
}
