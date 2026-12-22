// Review 2026-11-14d: a StackLayout lays out only the page it shows, and
// writing currentIndex marks the stack for the next layout pass -- but no pass
// ran unless something else on the screen asked for one, since which page
// shows is not a binding's geometry. A page shown for the first time stayed
// the nothing it had been (0 by 0, so blank) until some other change laid the
// screen out: found by histories of random layouts compared with a fresh
// screen given the same values.
//
//   .\tests\runtime-layout\stack-page-dtest.ps1
#include "stack-page-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 360.0f;
    o.height = 180.0f;
    o.scale  = 1.0f;
    return o;
}

// The colour at a point of the picture last drawn, as "rrggbb".
template <class S>
std::string at(S& s, int x, int y)
{
    const dil::test::Bitmap b = s.grab();
    if (!b.ok() || x >= b.w || y >= b.h)
        return "none";
    const uint8_t* p = &b.rgba[(size_t)(y * b.w + x) * 4];
    char buf[16];
    snprintf(buf, sizeof buf, "%02x%02x%02x", p[0], p[1], p[2]);
    return buf;
}

} // namespace

DIL_TEST(StackPage, a_page_bound_to_a_property_shows_in_the_frame_it_is_named)
{
    Screen<ui::StackPageProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(at(s, 50, 30), std::string("ff0000"));

    // One frame: nothing else changes, so nothing else asks for a layout.
    s->set_page(1);
    s.frame();
    DIL_EXPECT_COMPARE(at(s, 50, 30), std::string("00ff00"));

    s->set_page(2);
    s.frame();
    DIL_EXPECT_COMPARE(at(s, 50, 30), std::string("0000ff"));
    DIL_EXPECT_COMPARE(at(s, 20, 20), std::string("ffffff"));   // and what the page holds is placed

    // Back to pages laid out before.
    s->set_page(0);
    s.frame();
    DIL_EXPECT_COMPARE(at(s, 50, 30), std::string("ff0000"));
}

DIL_TEST(StackPage, a_page_a_handler_names_shows_at_once)
{
    Screen<ui::StackPageProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(at(s, 170, 30), std::string("ff0000"));
    s.tap(30.0f, 100.0f);
    DIL_EXPECT_COMPARE(at(s, 170, 30), std::string("00ff00"));
    s.tap(30.0f, 100.0f);
    DIL_EXPECT_COMPARE(at(s, 170, 30), std::string("0000ff"));
}

DIL_TEST(StackPage, an_index_that_named_no_page_names_one)
{
    Screen<ui::StackPageProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT2(at(s, 290, 30) != "ff0000" && at(s, 290, 30) != "00ff00", "no page shows for an index past the last");
    s->set_late(1);
    s.frame();
    DIL_EXPECT_COMPARE(at(s, 290, 30), std::string("00ff00"));
    s->set_late(0);
    s.frame();
    DIL_EXPECT_COMPARE(at(s, 290, 30), std::string("ff0000"));
}

// A SwipeView writes each page's size into the page. A page that is a component
// with a size of its own wrote that size back whenever its binding's value
// changed: 200 wide in a view of 100, so the page after it -- the one shown --
// stood 100 further on and the view showed the first page's second half.
DIL_TEST(StackPage, a_pagers_page_keeps_the_pagers_size)
{
    Screen<ui::StackPageProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(at(s, 50, 150), std::string("ffff00"));   // the second page, all of it
    DIL_EXPECT_COMPARE(at(s, 95, 165), std::string("ffff00"));

    s->set_big(true);
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(at(s, 50, 150), std::string("ffff00"));
    DIL_EXPECT_COMPARE(at(s, 5, 135), std::string("ffff00"));
    DIL_EXPECT_COMPARE(at(s, 95, 165), std::string("ffff00"));

    s->set_big(false);
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(at(s, 50, 150), std::string("ffff00"));
}

// A SwipeView's Flickable has `contentHeight: control.height`: written when the
// view changes size, and no binding's geometry, so nothing marked the Flickable
// and only its tick placed the content again, after the layout passes. Right
// on the screen, but a pass that lays out the whole tree had the new size
// before the incremental one did, which is what the layout check reports: each
// frame here fails the test if the two disagree.
DIL_TEST(StackPage, a_pager_that_changes_size_is_laid_out_as_the_whole_tree_would)
{
    const bool was = dil::layout_check();
    dil::set_layout_check(true);
    {
        Screen<ui::StackPageProbe> s(opts());
        DIL_EXPECT2(s.settle(), "the screen settles");
        s->set_tall(false);
        s.frames(4);
        DIL_EXPECT_COMPARE(at(s, 50, 140), std::string("ffff00"));
        DIL_EXPECT2(at(s, 50, 160) != "ffff00", "the view is 20 tall now");
        s->set_tall(true);
        s.frames(4);
        DIL_EXPECT_COMPARE(at(s, 50, 160), std::string("ffff00"));
        // ...and one in a GroupBox, which is as big as the view makes it: the
        // sizes a history of random layouts went through when it was reported.
        const double sizes[] = { 0.0, 120.0, 7.5, 33.0, 60.0, 1.0, 47.25, 20.0 };
        for (int i = 0; i < 24; ++i)
        {
            s->set_boxed(sizes[(i * 5 + 3) % 8]);
            if (i % 3 == 0)
                s->set_boxedPage((i / 3) % 3);
            s.frames(1 + i % 3);
        }
    }
    dil::set_layout_check(was);
}
