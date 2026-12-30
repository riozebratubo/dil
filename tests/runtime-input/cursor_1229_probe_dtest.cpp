// The pointer's shape over text (cursor-1229-probe.dil): what
// dil::input::cursor_shape() answers after a hover, which is what a desktop
// host shows. Before 2026-12-29 only a MouseArea or a HoverHandler that wrote
// cursorShape named one, so the pointer stayed an arrow over every field and
// every link.
//
//   .\tests\runtime-input\cursor-1229-dtest.ps1
#include "cursor-1229-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "tests/regress/dtest_bundle.h"

#include <stdio.h>

#include <string>

using dil::test::Screen;

namespace {

using P = ui::Cursor1229;

// Dil.CursorShape's numbers.
const int kArrow = 0, kIBeam = 4, kHand = 13, kForbidden = 14;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    return o;
}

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

// A real face, so the link's words have their own widths.
bool ready()
{
    static dil::font::Face* f = dil::font::load_file(repo("tests/data/fonts/opensans.ttf").c_str());
    DIL_EXPECT2(f != nullptr, "Open Sans loads from the repository");
    if (!f)
        return false;
    dil::font::set_default(f, 16.0f);
    return true;
}

int shape_at(Screen<P>& s, float x, float y)
{
    dil::input::hover(x, y, s.now(), dil::PointerDevice::Mouse, s.session());
    s.frames(2);
    return dil::input::cursor_shape(s.session());
}

} // namespace

DIL_TEST_SUITE_HOOKS(Cursor1229, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

DIL_TEST(Cursor1229, a_field_shows_the_i_beam)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(shape_at(s, 40.0f, 25.0f), kIBeam);    // 0: the arrow
    DIL_EXPECT_COMPARE(shape_at(s, 40.0f, 270.0f), kIBeam);   // a TextEdit too
    // Off it: the arrow again.
    DIL_EXPECT_COMPARE(shape_at(s, 5.0f, 5.0f), kArrow);
}

DIL_TEST(Cursor1229, read_only_text_follows_select_by_mouse)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(shape_at(s, 40.0f, 65.0f), kArrow);    // neither edited nor selected
    DIL_EXPECT_COMPARE(shape_at(s, 40.0f, 105.0f), kIBeam);   // selected by a mouse
}

DIL_TEST(Cursor1229, a_link_that_answers_shows_the_hand)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(shape_at(s, 30.0f, 145.0f), kHand);     // 0
    DIL_EXPECT_COMPARE(shape_at(s, 380.0f, 145.0f), kArrow);   // the same Text, past its words
    // No onLinkActivated: a click does nothing there, and the pointer says so.
    DIL_EXPECT_COMPARE(shape_at(s, 30.0f, 185.0f), kArrow);
}

DIL_TEST(Cursor1229, an_area_above_names_its_own)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(shape_at(s, 40.0f, 225.0f), kForbidden);
    DIL_EXPECT_COMPARE(shape_at(s, 300.0f, 225.0f), kIBeam);   // the field, right of the area
}

DIL_TEST(Cursor1229, leaving_the_window_is_the_arrow)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    DIL_EXPECT_COMPARE(shape_at(s, 40.0f, 25.0f), kIBeam);
    dil::input::leave(s.now(), s.session());
    s.frames(2);
    DIL_EXPECT_COMPARE(dil::input::cursor_shape(s.session()), kArrow);
}
