// The DIL framework review of 2026-11-04: each check failed before its fix.
// Built and run by tests\regress\dtest-run.ps1.
//
//   .\tests\regress\framework-1104\framework-1104-dtest.ps1
#include "framework-1104.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts(float w, float h, float scale = 1.0f)
{
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = scale;
    return o;
}

} // namespace

// GridLayout placement against the reference's (the reference run on the same grids, see the
// .dil): a child after one with Layout.row/column flows on from that cell, and
// an auto-placed rowSpan does not take a cell a row below already holds.
DIL_TEST(GridFlow, placement_follows_a_positioned_child)
{
    Screen<ui::GridFlow> s(opts(300.0f, 300.0f));
    EXPECT2(s.settle(), "settles");
    EXPECT_COMPARE((int)s->ax(), 0);
    EXPECT_COMPARE((int)s->ay(), 0);
    EXPECT_COMPARE((int)s->bx(), 10);
    EXPECT_COMPARE((int)s->by(), 10);
    EXPECT_COMPARE((int)s->cx(), 20);
    EXPECT_COMPARE((int)s->cy(), 10);
    EXPECT_COMPARE((int)s->dx(), 0);
    EXPECT_COMPARE((int)s->dy(), 20);
}

DIL_TEST(GridFlow, a_row_span_needs_every_row_it_covers)
{
    Screen<ui::GridFlow> s(opts(300.0f, 300.0f));
    EXPECT2(s.settle(), "settles");
    EXPECT_COMPARE((int)s->ex(), 0);
    EXPECT_COMPARE((int)s->ey(), 0);
    EXPECT_COMPARE((int)s->fx(), 10);
    // F's y is not compared: it centres it in its two rows (5), DIL fills the
    // cell's height by default (0) -- a deliberate difference of DIL's (see
    // GridLayout::arrange), not the placement this checks.
    EXPECT_COMPARE((int)s->hx(), 0);
    EXPECT_COMPARE((int)s->hy(), 10);
    EXPECT_COMPARE((int)s->px(), 0);
    EXPECT_COMPARE((int)s->py(), 0);
    EXPECT_COMPARE((int)s->qx(), 10);
    EXPECT_COMPARE((int)s->qy(), 10);
    EXPECT_COMPARE((int)s->rx(), 0);
    EXPECT_COMPARE((int)s->ry(), 20);
}

// A string literal's escapes as JavaScript's and the reference's (the reference run, the reference):
// an escaped character with no meaning of its own is that character, \b \f \v
// are control characters, and a backslash before a line break -- a CRLF here
// -- joins the lines. "\%" and "\." kept their backslash, and the CRLF ended
// the string at the LF.
DIL_TEST(EscapeJs, string_escapes_as_javascript)
{
    Screen<ui::EscapeJs> s(opts(10.0f, 10.0f));
    EXPECT2(s.settle(), "settles");
    EXPECT_COMPARE(std::string(s->pct()), std::string("50% off"));
    EXPECT_COMPARE(std::string(s->url()), std::string("http://x"));
    EXPECT_COMPARE(std::string(s->dot()), std::string("a.b"));
    EXPECT_COMPARE(std::string(s->ctl()), std::string("x\by\fz\v"));
    EXPECT_COMPARE(std::string(s->joined()), std::string("abcd"));
    EXPECT_COMPARE(std::string(s->held()), std::string("\n\t\"{}\xC3\xA9" "A"));
    EXPECT_COMPARE(std::string(s->mixed()), std::string("% w!"));
}

// Review 2026-11-04d. A settings store at a UTF-8 path -- the files directory
// under %LOCALAPPDATA% for a non-ASCII Windows user name -- is written and read
// at that name: the ANSI calls read the bytes in the code page, so on Windows
// the app's settings were never loaded (or went to a mojibake folder).
#include "dil/runtime/dil_settings.h"

#include <filesystem>

DIL_TEST(Utf8Paths1104d, a_utf8_path_is_that_name)
{
    const std::string     path = "framework-1104d-caf\xc3\xa9-\xe2\x82\xac.settings";   // where the exe runs
    const auto            on_disk = std::filesystem::u8path(path);
    std::error_code       ec;
    std::filesystem::remove(on_disk, ec);
    dil::settings::open(path);
    dil::settings::set_int("probe.u", 5);
    dil::settings::flush();
    EXPECT2(std::filesystem::exists(on_disk, ec), "written under the UTF-8 name");
    dil::settings::clear();
    dil::settings::open(path);
    EXPECT2(dil::settings::loaded(), "read back");
    EXPECT_COMPARE(dil::settings::get_int("probe.u", 0), 5);
    dil::settings::clear();
    dil::settings::open(std::string());   // nothing of this probe's left for the next suite
    std::filesystem::remove(on_disk, ec);
}

// The same for a picture saved by path (grabToImage's saveToFile, the
// clipboard's saveImage): dil::open_local() in place of fopen().
#include "dil/runtime/dil_encode.h"

DIL_TEST(Utf8Paths1104d, an_image_saves_to_a_utf8_path)
{
    const std::string path    = "framework-1104d-caf\xc3\xa9-\xe2\x82\xac.png";
    const auto        on_disk = std::filesystem::u8path(path);
    std::error_code   ec;
    std::filesystem::remove(on_disk, ec);
    const uint8_t px[4] = { 255, 0, 0, 255 };
    EXPECT2(dil::write_image_file(path, px, 1, 1), "written");
    EXPECT2(std::filesystem::exists(on_disk, ec), "under the UTF-8 name");
    std::filesystem::remove(on_disk, ec);
}
