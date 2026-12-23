// Controls review 2026-11-24b (pass 40),
// with a real face so text draws and snaps.
// - Ctl1124bSwipe: a SwipeDelegate swiped open and closed draws its label
//   where an untouched one does. Failed before the fix in every style but
//   simple: Item::arrange_to shifted the row frame by frame, the steps did
//   not cancel in floats, and the label rested at x 21.999998, drawn a pixel
//   left by font::draw()'s floorf.
// - Ctl1124bDelay: a checked DelayButton at full progress shows no sweep
//   (the label's own ink at a fifth over the button washed the checked
//   label out); a style with a foot track (material2's) keeps it.
// - Ctl1124bColours: the colour pairs the review measured, light and dark,
//   from Theme alone: the SpinBox box and its number (simple's was accent on
//   accent), the ComboBox list's current row and its text (materialyou's
//   1.16:1 in dark), and, in the styles with palettes of their own, the
//   highlighted Button, accent text and the placeholder; material2's
//   default accent at its theme shade (Pink 200 in dark).
//
//   .\tests\controls-core\review-1124b-dtest.ps1 [-Style simple]
#include "review-1124b-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

#include <math.h>
#include <stdio.h>
#include <string>

using dil::test::Bitmap;
using dil::test::Screen;

namespace {
void save_all() { dtest_bundle::save_fonts(); }
void restore_all()
{
    dtest_bundle::restore_fonts();
    ui::Theme::set_dark(false);
}
} // namespace

DIL_TEST_SUITE_HOOKS(Ctl1124bSwipe, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124bDelay, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124bColours, save_all, restore_all, nullptr, nullptr);

namespace r1124b {

using P = ui::Review1124b;
using S = Screen<P>;

static dil::test::ScreenOptions opts()
{
    static bool              tried = false;
    static dil::font::Face*  face  = nullptr;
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
    o.width  = 600.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    return o;
}

static bool same_pixels(const Bitmap& a, const Bitmap& b)
{
    return a.ok() && b.ok() && a.w == b.w && a.h == b.h && a.rgba == b.rgba;
}

// ---- WCAG 2 contrast ----------------------------------------------------------

struct Rgb
{
    double r, g, b, a;
};

static Rgb rgb(dil::Color c)
{
    const uint32_t v = c.u32();
    return Rgb{ (v & 0xff) / 255.0, ((v >> 8) & 0xff) / 255.0, ((v >> 16) & 0xff) / 255.0, ((v >> 24) & 0xff) / 255.0 };
}

// `top` over `under` (which is taken as opaque).
static Rgb over(Rgb top, Rgb under)
{
    return Rgb{ top.r * top.a + under.r * (1 - top.a), top.g * top.a + under.g * (1 - top.a),
                top.b * top.a + under.b * (1 - top.a), 1.0 };
}

static double lum(Rgb c)
{
    auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin(c.r) + 0.7152 * lin(c.g) + 0.0722 * lin(c.b);
}

static double ratio(Rgb ink, Rgb bg)
{
    const double a = lum(over(ink, bg)), b = lum(bg);
    return (fmax(a, b) + 0.05) / (fmin(a, b) + 0.05);
}

static void at_least(double got, double want, const char* what, bool dark)
{
    char msg[160];
    snprintf(msg, sizeof msg, "%s (%s): %.2f:1, want %.1f:1", what, dark ? "dark" : "light", got, want);
    DIL_EXPECT2(got >= want, msg);
}

} // namespace r1124b

using namespace r1124b;

DIL_TEST(Ctl1124bSwipe, open_close_round_trip_lands_where_it_began)
{
    ui::Theme::set_dark(false);
    S s(opts());
    s.settle();
    const float before = s.find("#sd text:'Swipe me'").rect().x;
    const float rest   = s.find("#sdRest text:'Swipe me'").rect().x;
    DIL_EXPECT_COMPARE(before, rest);

    s.call(&P::fn_openSwipe);
    s.advance(1000);
    s.settle();
    s.call(&P::fn_closeSwipe);
    s.advance(1000);
    s.settle();

    const float after = s.find("#sd text:'Swipe me'").rect().x;
    char msg[120];
    snprintf(msg, sizeof msg, "label x %.9f after the round trip, %.9f before", after, before);
    DIL_EXPECT2(after == before, msg);

    // And it draws as the untouched row below it does.
    const Bitmap all = s.grab();
    dil::Rect    a   = s.find("#sd").rect();
    dil::Rect    b   = s.find("#sdRest").rect();
    DIL_EXPECT(same_pixels(all.crop(a), all.crop(b)));
}

DIL_TEST(Ctl1124bDelay, checked_full_shows_no_sweep)
{
    S s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(s.find("#dbFull").prop("checked"), std::string("true"));
    DIL_EXPECT_COMPARE(s.find("#dbFull").prop("progress"), std::string("1"));
    // material2's foot track stays (coloured for checked, off the label).
    DIL_EXPECT_COMPARE(s.find("#dbFull").prop("dil_shownProgress"),
                       std::string(ui::Theme::delayBarHeight() > 0 ? "1" : "0"));
    // Unchecked again, the sweep is drawn as it drains.
    s.call(&P::fn_uncheckDelay);
    DIL_EXPECT(s.find("#dbFull").prop("dil_shownProgress") != "0");
}

DIL_TEST(Ctl1124bColours, measured_pairs_read)
{
    for (int dark = 0; dark < 2; ++dark)
    {
        ui::Theme::set_dark(dark != 0);
        S s(opts());   // the theme's bindings settled for this mode
        s.settle();
        const bool d = dark != 0;

        // SpinBox: its number on its box, where the box is the fill (not an
        // outlined field). simple's was 3.5:1, its -/+ 1.00:1.
        if (!ui::Theme::spinBoxOutlined())
        {
            const Rgb box = over(rgb(ui::Theme::spinBoxColor()), rgb(ui::Theme::window()));
            at_least(ratio(rgb(ui::Theme::labelColor()), box), 4.5, "SpinBox number on its box", d);
            at_least(ratio(rgb(ui::Theme::flatButtonTextColor()), box), 3.0, "SpinBox -/+ on its box", d);
        }

        // ComboBox list: the current row's text on its fill (materialyou's was
        // 1.16:1 in dark).
        if (ui::Theme::comboCurrentFill() && !ui::Theme::comboRowsAccent())
        {
            const Rgb card = over(rgb(ui::Theme::comboPopupColor()), rgb(ui::Theme::window()));
            const Rgb row  = over(rgb(ui::Theme::comboRowHighlight()), card);
            at_least(ratio(rgb(ui::Theme::comboRowHighlightText()), row), 4.5, "ComboBox current row", d);
        }

        // A style copying a platform's look keeps the platform's numbers
        // (finding 9): material2's (its rows) and iOS's (a
        // check on the current row). The others' own palettes must read.
        const bool platform_look = ui::Theme::comboRowsAccent() || ui::Theme::comboCurrentCheck();
        if (!platform_look)
        {
            // A highlighted Button's label on its fill (simple's was 3.0:1).
            const Rgb fill = over(rgb(ui::Theme::highlightedButtonColor()), rgb(ui::Theme::window()));
            at_least(ratio(rgb(ui::Theme::highlightedButtonTextColor()), fill), 4.5, "highlighted Button", d);
            // Accent-coloured text on the page: a flat highlighted Button
            // (simple's dark accent was the light one, 2.9-3.9:1).
            at_least(ratio(rgb(ui::Theme::flatHighlightedButtonTextColor()), rgb(ui::Theme::window())), 4.5,
                     "accent text on the page", d);
            // A field's placeholder (materialyou's at 60% was 2.35:1).
            at_least(ratio(rgb(ui::Theme::placeholderText()), rgb(ui::Theme::window())), 4.5, "placeholder", d);
        }

        // material2's default accent at its theme shade: Pink 500 light,
        // Pink 200 dark (it was Pink 500 in both).
        if (ui::Theme::comboRowsAccent() && !ui::Theme::customAccent())
        {
            const uint32_t want = d ? 0xffb18ff4u : 0xff631ee9u;   // ABGR of #f48fb1 / #e91e63
            DIL_EXPECT_COMPARE(ui::Theme::accent().u32(), want);
        }
    }
}
