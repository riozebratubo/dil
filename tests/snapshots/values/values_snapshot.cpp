// Numbers that come out of formulas due to be rewritten: lighter()/darker(),
// MultiEffect's blur radius, box shadows, mask thresholds and the picker
// square. The tables are exact; pixels are sampled on a grid.
#include "values.dil.h"

#include "snapshot.h"

#include <stdarg.h>

#include "dil/render/dil_box_shadow.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_colorpick.h"
#include "dil/runtime/dil_effects.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

using dil::test::Screen;

namespace {

const std::string kRoot = SNAPSHOT_ROOT;

void add(std::string& out, const char* fmt, ...)
{
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    out += buf;
}

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 480.0f;
    o.height = 360.0f;
    o.scale  = 1.0f;
    o.dt     = 1.0f / 60.0f;
    return o;
}

// The pixel at (x, y) as RRGGBB; the screens are opaque.
void add_pixel(std::string& out, const dil::test::Bitmap& bm, int x, int y)
{
    if (x < 0 || y < 0 || x >= bm.w || y >= bm.h)
    {
        out += " ------";
        return;
    }
    const uint8_t* p = &bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4];
    add(out, " %02x%02x%02x", p[0], p[1], p[2]);
}

void screen_part(int part, int step, const std::string& name)
{
    Screen<ui::Values> s(opts());
    (*s).set_part(part);
    s.settle();
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    std::string out;
    for (int y = step / 2; y < bm.h; y += step)
    {
        add(out, "%d:", y);
        for (int x = step / 2; x < bm.w; x += step)
            add_pixel(out, bm, x, y);
        out += "\n";
    }
    const std::string why = snapshot::check_text(kRoot, name + ".txt", out, true);   // pixels
    EXPECT2(why.empty(), why);
    const std::string picture = snapshot::check_image(kRoot, name + ".png", bm);
    EXPECT2(picture.empty(), picture);
}

// Every string of up to three of these, then some longer ones.
std::vector<std::string> number_inputs()
{
    const std::string alphabet = "0159-+.e";
    std::vector<std::string> in = { "" };
    for (size_t from = 0, len = 1; len <= 3; ++len)
    {
        const size_t to = in.size();
        for (size_t i = from; i < to; ++i)
            for (char c : alphabet)
                in.push_back(in[i] + c);
        from = to;
    }
    for (const char* s : { "1000", "9999", "10000", "-100", "-101", "-1000", "+100", "100.0", "99.99", "99.999",
                           "0.001", "1.5000", "-1.501", "1.5e2", "1.5e+2", "15e-1", "1e400", "2147483647",
                           "2147483648", "-2147483648", "-2147483649", "99999999999999999999", "0005", "-0",
                           "1-", "5+", "12-", "1,5", "1.234e1", " 1", "1 ", "e1", ".e1", "-.5", "+.5", "--1" })
        in.push_back(s);
    return in;
}

std::u32string wide(const std::string& s) { return std::u32string(s.begin(), s.end()); }
std::string    narrow(const std::u32string& s) { return std::string(s.begin(), s.end()); }

} // namespace

DIL_TEST(Values, validators)
{
    const int ints[][2] = { { -2147483647 - 1, 2147483647 }, { 0, 100 }, { -100, 100 }, { 10, 20 },
                            { -20, -10 }, { 5, 5 }, { -5, 1000 }, { 100, 10 } };
    struct D { double bottom, top; int decimals; bool scientific; };
    const double inf = 1.0e308 * 10.0;
    const D doubles[] = { { -inf, inf, 1000, true }, { 0, 100, 2, false }, { -1.5, 1.5, 3, false },
                          { 10, 20, 2, true }, { -100, -10, 1, false }, { 0, 1000, 0, false },
                          { -inf, inf, 2, false } };
    std::string out = "# text, then Int for 8 ranges and Double for 7: A acceptable, i intermediate, . invalid\n";
    for (const std::string& t : number_inputs())
    {
        add(out, "'%s' ", t.c_str());
        for (const auto& r : ints)
        {
            dil::IntValidator v;
            v.bottom = r[0];
            v.top    = r[1];
            out += ".iA"[v.validate(wide(t))];
        }
        out += ' ';
        for (const D& d : doubles)
        {
            dil::DoubleValidator v;
            v.bottom   = d.bottom;
            v.top      = d.top;
            v.decimals = d.decimals;
            v.notation = d.scientific ? dil::DoubleValidator::Notation::Scientific
                                      : dil::DoubleValidator::Notation::Standard;
            out += ".iA"[v.validate(wide(t))];
        }
        out += "\n";
    }
    const std::string why = snapshot::check_text(kRoot, "validators.txt", out);
    EXPECT2(why.empty(), why);
}

DIL_TEST(Values, input_masks)
{
    const char* masks[]  = { "000.000.000.000", "9999-99-99", "AA-99;_", ">AAA<aaa", "(999) 999-9999;0",
                             "HH:HH", "Aaaaaaa", "9#D-XX", "\\A99-!nn", "[AA]-{99}" };
    const char* inputs[] = { "", "1", "192.168.1.1", "192168001001", "1.2.3.4", "1..2", "19910203",
                             "1991-02-03", "1991--02", "1991-2-3", "-", "--", "ab12", "ab-12", "a1b2", "AbCdEf",
                             "5551234567", "(555) 123-4567", "555)123", "( 5", "0a0b", "de:ad", "de::ad",
                             "Joao", "1+2-ab", "A12xy", "_", "ab__", "1 2", "12345678901234567890", ".",
                             "..1", "1.", "1.-", "x.y" };
    std::string out = "# mask | raw | cursor 0, middle, end: text@cursor or refused | lenient | complete\n";
    for (const char* m : masks)
    {
        dil::InputMask mask;
        VERIFY2(mask.set(m), m);
        for (const char* raw : inputs)
        {
            const std::u32string w = wide(raw);
            add(out, "%s | %s |", m, raw);
            for (int at : { 0, (int)w.size() / 2, (int)w.size() })
            {
                std::u32string text;
                int            cursor = 0;
                if (mask.format(w, at, text, cursor))
                    add(out, " %s@%d", narrow(text).c_str(), cursor);
                else
                    out += " refused";
            }
            const std::u32string lenient = mask.format_lenient(w);
            add(out, " | %s | %d\n", narrow(lenient).c_str(), mask.complete(lenient) ? 1 : 0);
        }
    }
    const std::string why = snapshot::check_text(kRoot, "input_masks.txt", out);
    EXPECT2(why.empty(), why);
}

DIL_TEST(Values, picker_hsv_hsl)
{
    std::string out = "# h s x a: as HSL -> to_hsv, as HSV -> to_hsl\n";
    const float steps[] = { 0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f };
    for (float s : steps)
        for (float x : steps)
        {
            const auto v = dil::colorpick::to_hsv(dil::colorpick::Hsl{ 0.3f, s, x, 0.5f });
            const auto l = dil::colorpick::to_hsl(dil::colorpick::Hsv{ 0.3f, s, x, 0.5f });
            add(out, "%.2f %.2f: %.4f %.4f %.4f %.2f | %.4f %.4f %.4f %.2f\n", s, x, v.h, v.s, v.v, v.a,
                l.h, l.s, l.l, l.a);
        }
    const std::string why = snapshot::check_text(kRoot, "picker_hsv_hsl.txt", out);
    EXPECT2(why.empty(), why);
}

DIL_TEST(Values, lighter_and_darker)
{
    const int levels[] = { 0, 1, 51, 127, 128, 200, 254, 255 };
    const float factors[] = { 0.5f, 0.99f, 1.0f, 1.01f, 1.1f, 1.25f, 1.5f, 2.0f, 3.0f, 10.0f };
    std::string out = "# r g b factor lighter darker (AABBGGRR)\n";
    for (int r : levels)
        for (int g : levels)
            for (int b : levels)
                for (float f : factors)
                {
                    const dil::Color c = dil::Color::rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, 0xC0);
                    add(out, "%d %d %d %.2f %08x %08x\n", r, g, b, f, dil::lighter(c, f).v, dil::darker(c, f).v);
                }
    const std::string why = snapshot::check_text(kRoot, "lighter_darker.txt", out);
    EXPECT2(why.empty(), why);
}

DIL_TEST(Values, blur_radius)
{
    Screen<ui::Values> s(opts());
    s.settle();
    std::string out = "# blurMax amount multiplier radius (px at scale 1)\n";
    for (float max : { -1.0f, 8.0f, 16.0f, 32.0f, 64.0f })
        for (float mul : { 0.0f, 0.5f, 1.0f })
            for (int i = 0; i <= 40; ++i)
            {
                dil::MultiEffectDef m;
                m.blur_max        = max;
                m.blur_multiplier = mul;
                const float amount = (float)i / 40.0f;
                add(out, "%g %.3f %g %.4f\n", max, amount, mul, dil::multi_blur_radius(m, amount));
            }
    const std::string why = snapshot::check_text(kRoot, "blur_radius.txt", out);
    EXPECT2(why.empty(), why);
}

DIL_TEST(Values, box_shadow)
{
    Screen<ui::Values> s(opts());
    s.settle();
    struct Case { float radius, blur, spread, w, h; };
    const Case cases[] = {
        { 0, 10, 0, 80, 60 },  { 8, 10, 0, 80, 60 },  { 30, 10, 0, 80, 60 }, { 60, 10, 0, 80, 60 },
        { 8, 0, 0, 80, 60 },   { 8, 2, 0, 80, 60 },   { 8, 30, 0, 80, 60 },  { 30, 30, 0, 80, 60 },
        { 0, 10, 8, 80, 60 },  { 4, 10, 8, 80, 60 },  { 8, 10, 8, 80, 60 },  { 16, 10, 8, 80, 60 },
        { 8, 10, -8, 80, 60 }, { 30, 4, 20, 80, 60 }, { 20, 20, 4, 40, 40 }, { 50, 8, 0, 100, 40 },
    };
    std::string out = "# case: radius blur spread w h, then alpha along the middle row, the middle column\n"
                      "# and a diagonal into the top-left corner, every 2 px\n";
    int n = 0;
    for (const Case& c : cases)
    {
        const int W = 240, H = 200;
        dil::RectShadowSpec spec;
        spec.a      = { 120.0f - c.w * 0.5f, 100.0f - c.h * 0.5f };
        spec.b      = { 120.0f + c.w * 0.5f, 100.0f + c.h * 0.5f };
        spec.blur   = c.blur;
        spec.spread = c.spread;
        spec.radii  = dil::Corners{ c.radius, c.radius, c.radius, c.radius };
        dil::DrawList dl;
        dl.begin({ 0.0f, 0.0f, (float)W, (float)H });
        dl.add_rect_filled({ 0.0f, 0.0f }, { (float)W, (float)H }, 0xFFFFFFFFu);
        dil::draw_rect_shadow(dl, spec);
        const dil::test::Bitmap bm = dil::test::grab_draw_list(dl, W, H);
        VERIFY2(bm.ok(), "the shadow grabs");
        const auto ink = [&bm](int x, int y) { return 255 - bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4]; };
        add(out, "case %d: %g %g %g %g %g\n", n, c.radius, c.blur, c.spread, c.w, c.h);
        out += "row";
        for (int x = 0; x < W; x += 2)
            add(out, " %d", ink(x, 100));
        out += "\ncol";
        for (int y = 0; y < H; y += 2)
            add(out, " %d", ink(120, y));
        out += "\ndia";
        const int x0 = (int)spec.a.x - 30, y0 = (int)spec.a.y - 30;
        for (int k = 0; k < 70; k += 2)
            add(out, " %d", x0 + k >= 0 && y0 + k >= 0 ? ink(x0 + k, y0 + k) : 0);
        out += "\n";
        const std::string picture = snapshot::check_image(kRoot, "box_shadow_" + std::to_string(n) + ".png", bm);
        EXPECT2(picture.empty(), picture);
        ++n;
    }
    const std::string why = snapshot::check_text(kRoot, "box_shadow.txt", out, true);   // pixels
    EXPECT2(why.empty(), why);
}

DIL_TEST(Values, mask_thresholds)
{
    screen_part(1, 4, "mask");
}

DIL_TEST(Values, multi_effect_blur)
{
    screen_part(2, 4, "multi_blur");
}

DIL_TEST(Values, picker_square)
{
    screen_part(3, 6, "picker");
}
