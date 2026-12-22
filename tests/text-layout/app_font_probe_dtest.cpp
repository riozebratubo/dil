// The app font changed at run time (2026-10-24): a Text written in the app's
// own files with no size of its own draws at font::set_app_font()'s size, and
// calling it again -- an app's font size setting does, on each change --
// re-lays that Text and what holds it out on the next frame, without a
// restart. A Text that names its size keeps it.
//
//   .\tests\text-layout\app-font-dtest.ps1
#include "app-font-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "tests/regress/dtest_bundle.h"

#include <math.h>
#include <stdio.h>

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 800.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

// A file of the repository: up from this source (whose path the runner spells
// with a "..") to the first folder that has it.
std::string repo(const char* rel)
{
    std::string here = __FILE__;
    for (size_t cut; (cut = here.find_last_of("/\\")) != std::string::npos;)
    {
        here = here.substr(0, cut);
        const std::string path = here + "/" + rel;
        if (FILE* f = fopen(path.c_str(), "rb"))
        {
            fclose(f);
            return path;
        }
    }
    return rel;
}

std::string str(float v)
{
    char b[32];
    snprintf(b, sizeof b, "%.3f", v);
    return b;
}

} // namespace

// Its default face (and app font) goes back when the suite ends: the probes after it in
// tests\regress\dtest-run.ps1's bundle start with none, as in an exe of their own.
DIL_TEST_SUITE_HOOKS(AppFont, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

DIL_TEST(AppFont, follows_set_app_font_at_run_time)
{
    dil::font::Face* open_sans =
        dil::font::load_file(repo("tests/data/fonts/opensans.ttf").c_str());
    EXPECT2(open_sans != nullptr, "Open Sans loads from the repository");
    if (!open_sans)
        return;
    dil::font::set_default(open_sans, 14.0f);
    dil::font::set_app_font("", 17.0f);

    Screen<ui::AppFontProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    auto* plain  = dynamic_cast<dil::Text*>(s.find("#plain").item());
    auto* sized  = dynamic_cast<dil::Text*>(s.find("#sized").item());
    auto* column = s.find("#column").item();
    EXPECT2(plain && sized && column, "the two Texts and their Column");
    if (!plain || !sized || !column)
        return;

    const float plain_w  = plain->content_width();
    const float plain_h  = plain->frame.h;
    const float sized_w  = sized->content_width();
    const float column_h = column->frame.h;

    dil::font::set_app_font("", 25.0f);
    EXPECT2(s.settle(), "the screen settles again");

    // Wider by about 25 / 17, give or take rounding and kerning.
    const float ratio = plain->content_width() / plain_w;
    EXPECT2(fabsf(ratio - 25.0f / 17.0f) < 0.05f,
            "the plain Text grows with the app font: " + str(plain_w) + " -> " +
                str(plain->content_width()));
    EXPECT2(plain->frame.h > plain_h + 5.0f,
            "the plain Text is taller: " + str(plain_h) + " -> " + str(plain->frame.h));
    EXPECT2(fabsf(sized->content_width() - sized_w) < 0.01f,
            "the sized Text keeps its size: " + str(sized_w) + " -> " + str(sized->content_width()));
    EXPECT2(fabsf(column->frame.h - column_h - (plain->frame.h - plain_h)) < 0.01f,
            "the Column grows by what the plain Text did: " + str(column_h) + " -> " + str(column->frame.h));

    dil::font::set_app_font("", 0.0f);
}
