// What a Text reports about itself (text-report-1111-probe.dil): contentWidth
// and contentHeight by name, the painted layout rather than the last one made,
// implicitWidth read from a function, and the width of a line cut anywhere.
// From the comparison with of 2026-11-11g; the comment beside a check
// is what DIL said before.
//
//   .\tests\text-layout\text-report-1111-dtest.ps1
#include "text-report-1111-probe.dil.h"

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
    o.width  = 400.0f;
    o.height = 300.0f;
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

bool ready()
{
    static dil::font::Face* f = dil::font::load_file(repo("tests/data/fonts/opensans.ttf").c_str());
    EXPECT2(f != nullptr, "Open Sans loads from the repository");
    if (!f)
        return false;
    dil::font::set_default(f, 16.0f);
    return true;
}

} // namespace

// The default face goes back when the suite ends, for the probes after it in
// tests\regress\dtest-run.ps1's bundle.
DIL_TEST_SUITE_HOOKS(TextReport1111, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

DIL_TEST(TextReport1111, a_text_reports_what_is_painted)
{
    if (!ready())
        return;
    using P = ui::TextReport1111;
    Screen<P> s(opts());
    s.frames(4);

    DIL_EXPECT(s->cut());
    DIL_EXPECT(s->shown() > 20.0 && s->shown() <= 60.0);
    DIL_EXPECT_COMPARE(s->painted(), s->shown());
    DIL_EXPECT(s->shownHeight() > 10.0);
    DIL_EXPECT(s->lines() > 2);

    // Its implicitWidth is asked for, which measures it unelided...
    double whole = 0.0, tall = 0.0;
    s.call_with([&](P& p, const dil::Ctx& c) { whole = p.fn_whole(c); tall = p.fn_wholeHeight(c); });
    DIL_EXPECT(whole > 100.0);
    DIL_EXPECT(tall > 40.0);
    s.frames(2);
    // ...and it still says what stands on screen.
    DIL_EXPECT(s->cut());                                    // false
    DIL_EXPECT(s->shown() <= 60.0);                          // the whole string's width
    DIL_EXPECT(s->lines() > 2);

    // New text is reported once it is laid out.
    s.call_with([](P& p, const dil::Ctx&) { p.set_body("ab"); });
    s.frames(3);
    DIL_EXPECT(!s->cut());
    DIL_EXPECT_COMPARE(s->lines(), 1);
}

DIL_TEST(TextReport1111, a_blank_that_fits_at_a_break_anywhere_hangs)
{
    if (!ready())
        return;
    using P = ui::TextReport1111Any;
    Screen<P> s(opts());
    s.frames(4);

    DIL_EXPECT_COMPARE(s->lines(), 2);
    DIL_EXPECT(s->blank() > 1.0);
    DIL_EXPECT2(fabs(s->shown() - s->word()) < 0.5,
                "the lines are " + std::to_string(s->shown()) + " wide; want the word's " + std::to_string(s->word()) +
                    " (it was the word and its blank)");
}
