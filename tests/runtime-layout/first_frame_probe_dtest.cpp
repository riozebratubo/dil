// 2026-11-17 (Files): the first frame after a change is the settled picture.
// A value a binding reads from laid-out geometry (a box's width, a button's
// height) used to be worked out a pass behind what the layout then did, and
// only one extra pass ran in the frame: what moved below that waited for the
// next frame, so the first frame drew things where they were going to leave
// (Files' Keys page: every clear button at x 0; its Commands page: "Add a
// command" above its button). first-frame-probe.dil.
//
//   .\tests\runtime-layout\first-frame-dtest.ps1
#include "first-frame-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 420.0f;
    o.height = 180.0f;
    o.scale  = 1.0f;
    return o;
}

// The first rectangle of pixels where two pictures differ, as "x,y" (or "same").
std::string first_difference(const dil::test::Bitmap& a, const dil::test::Bitmap& b)
{
    if (!a.ok() || !b.ok())
        return "no picture";
    if (a.w != b.w || a.h != b.h)
        return "sizes differ";
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x)
        {
            const size_t i = (size_t)(y * a.w + x) * 4;
            if (a.rgba[i] != b.rgba[i] || a.rgba[i + 1] != b.rgba[i + 1] || a.rgba[i + 2] != b.rgba[i + 2])
                return std::to_string(x) + "," + std::to_string(y);
        }
    return "same";
}

// One change, then: the first frame drawn after it, against the screen settled.
template <class S, class F>
std::string first_vs_settled(S& s, F change)
{
    change();
    s.frame();
    const dil::test::Bitmap first = s.grab();
    s.settle();
    const dil::test::Bitmap settled = s.grab();
    return first_difference(first, settled);
}

} // namespace

DIL_TEST(FirstFrame, a_page_shown_draws_its_button_label_in_place)
{
    Screen<ui::FirstFrameProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(first_vs_settled(s, [&] { s->set_page(true); }), std::string("same"));
}

DIL_TEST(FirstFrame, rows_made_as_a_list_grows_place_what_reads_their_width)
{
    Screen<ui::FirstFrameProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(first_vs_settled(s, [&] { s->set_rows(4); }), std::string("same"));
    DIL_EXPECT_COMPARE(first_vs_settled(s, [&] { s->set_rows(5); }), std::string("same"));
}

DIL_TEST(FirstFrame, an_item_shown_places_its_child_from_its_width)
{
    Screen<ui::FirstFrameProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(first_vs_settled(s, [&] { s->set_panel(true); }), std::string("same"));
}

DIL_TEST(FirstFrame, a_box_resized_moves_what_hangs_from_it_at_once)
{
    Screen<ui::FirstFrameProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(first_vs_settled(s, [&] { s->set_wide(190); }), std::string("same"));
    DIL_EXPECT_COMPARE(first_vs_settled(s, [&] { s->set_wide(80); }), std::string("same"));
}

// The frame a click's handler ran in, against the settled picture: the change
// comes from a handler, through a property worked out from what it wrote.
template <class S>
std::string click_vs_settled(S& s, float x, float y)
{
    s.press(1, x, y, dil::PointerDevice::Mouse);
    s.release(1, x, y, dil::PointerDevice::Mouse);   // its frame runs onClicked
    const dil::test::Bitmap first = s.grab();
    s.settle();
    return first_difference(first, s.grab());
}

DIL_TEST(FirstFrame, a_page_a_click_shows_draws_its_button_label_in_place)
{
    Screen<ui::FirstFrameProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(click_vs_settled(s, 50.0f, 172.0f), std::string("same"));
}

DIL_TEST(FirstFrame, rows_a_click_brings_place_what_reads_their_width)
{
    Screen<ui::FirstFrameProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(click_vs_settled(s, 160.0f, 172.0f), std::string("same"));
}

DIL_TEST(FirstFrame, everything_at_once)
{
    Screen<ui::FirstFrameProbe> s(opts());
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT_COMPARE(first_vs_settled(s, [&] {
                           s->set_page(true);
                           s->set_rows(6);
                           s->set_panel(true);
                           s->set_wide(160);
                       }),
                       std::string("same"));
}
