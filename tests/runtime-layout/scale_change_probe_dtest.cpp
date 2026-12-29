// The display's scale changing while a screen is up (scale-change-probe.dil):
// what was sized in pixels follows it, as what bindings give always did.
// Review 2026-11-14; each test failed before its fix.
//
//   .\tests\runtime-layout\scale-change-dtest.ps1
#include "scale-change-probe.dil.h"

#include "dil/runtime/dil_screen.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cmath>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions at(float scale)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 300.0f;
    o.scale  = scale;
    dil::screen::set_density(scale, 160.0f * scale);
    return o;
}

// The window lands on a monitor of another DPI: the frame's scale and what
// the host tells the runtime about the display.
template <class P>
void move_to(Screen<P>& s, float scale)
{
    s.set_scale(scale);
    dil::screen::set_density(scale, 160.0f * scale);
    s.frames(6);
}

bool near(float a, float b, float tol = 0.51f) { return std::fabs(a - b) <= tol; }

} // namespace

DIL_TEST(ScaleChange, a_length_a_handler_wrote_follows_the_scale)
{
    using P = ui::ScaleWritten;
    Screen<P> s(at(1.0f));
    s.frames(3);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_write(c); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s.find("#box").rect().w, 120.0f);
    move_to(s, 1.5f);

    const dil::Rect box = s.find("#box").rect();
    DIL_EXPECT_COMPARE(box.x, 45.0f);     // 30: the pixels of the old scale
    DIL_EXPECT_COMPARE(box.y, 60.0f);
    DIL_EXPECT_COMPARE(box.w, 180.0f);    // 120
    DIL_EXPECT_COMPARE(box.h, 75.0f);
    // The Row's spacing, written: 16 dp between its two 20 dp boxes.
    DIL_EXPECT_COMPARE(s.find("#r1").rect().x - s.find("#r0").rect().x, 54.0f);   // 46
    // A binding a handler replaced: the written 90 dp, not the binding's 60.
    DIL_EXPECT_COMPARE(s.find("#bound").rect().w, 135.0f);                         // 90

    // ...and back: exactly where a screen started at this scale has them.
    move_to(s, 1.0f);
    DIL_EXPECT_COMPARE(s.find("#box").rect().w, 120.0f);
    DIL_EXPECT_COMPARE(s.find("#box").rect().x, 30.0f);
}

DIL_TEST(ScaleChange, a_length_written_on_a_path_element_follows_the_scale)
{
    using P = ui::ScalePart;
    Screen<P> s(at(1.0f));
    s.frames(3);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_write(c); });
    s.frames(3);
    move_to(s, 2.0f);
    // The corner the line goes to is drawn there: 90 dp across is inside
    // the fill (it stopped at 60, the old pixels).
    const dil::test::Bitmap b = s.grab();
    const uint8_t* px = &b.rgba[(size_t)(40 * b.w + 180) * 4];
    DIL_EXPECT_COMPARE((int)px[0], 0xff);
    DIL_EXPECT_COMPARE((int)px[1], 0xcc);
}

DIL_TEST(ScaleChange, a_scrolled_view_keeps_what_it_shows)
{
    using P = ui::ScaleScrolled;
    Screen<P> s(at(1.0f));
    s.frames(3);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_scroll(c); });
    s.frames(80);
    DIL_EXPECT(near((float)s->listAt(), 250.0f));
    DIL_EXPECT(near((float)s->flickAt(), 280.0f));
    move_to(s, 2.0f);
    s.frames(80);
    // contentY reads in dp: the same rows at the top (it was 125 and 140,
    // the old pixels over the new scale).
    DIL_EXPECT(near((float)s->listAt(), 250.0f));
    DIL_EXPECT(near((float)s->flickAt(), 280.0f));
    // The mark 20 dp below the Flickable's top, as before.
    DIL_EXPECT(near(s.find("#mark").rect().y, 40.0f));
}

DIL_TEST(ScaleChange, a_table_measures_its_columns_again)
{
    using P = ui::ScaleTable;
    const auto look = [](Screen<P>& s) {
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_look(c); });
        s.frames(2);
        return (float)s->first();
    };
    float fresh = 0.0f;
    {
        Screen<P> s(at(2.0f));
        s.frames(6);
        fresh = look(s);
    }
    Screen<P> s(at(1.0f));
    s.frames(6);
    const float was = look(s);
    DIL_EXPECT(was > 10.0f);
    move_to(s, 2.0f);
    DIL_EXPECT(near(look(s), fresh, 1.0f));   // `was`: half as wide as its cells are now
}

DIL_TEST(ScaleChange, a_split_view_keeps_its_panes_shares)
{
    using P = ui::ScaleSplit;
    Screen<P> s(at(1.0f));
    s.frames(6);
    DIL_EXPECT(near(s.find("#left").rect().w, 100.0f, 1.0f));
    const float right = s.find("#right").rect().w;
    move_to(s, 2.0f);
    DIL_EXPECT(near(s.find("#left").rect().w, 200.0f, 2.0f));
    DIL_EXPECT(near(s.find("#right").rect().w, right * 2.0f, 2.0f));   // right * 2 + 100: the room the left one left
}

DIL_TEST(ScaleChange, a_write_replaces_the_binding_an_instances_component_gave)
{
    using P = ui::ScaleGiven;
    Screen<P> s(at(1.0f));
    s.frames(3);
    DIL_EXPECT_COMPARE(s->instanceWidth(), 100.0);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_setW(c, 50.0); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->instanceWidth(), 50.0);
    DIL_EXPECT_COMPARE(s->plainWidth(), 50.0);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_grow(c); });
    s.frames(3);
    DIL_EXPECT_COMPARE(s->plainWidth(), 50.0);      // a plain element's binding was always replaced
    DIL_EXPECT_COMPARE(s->instanceWidth(), 50.0);   // 200: the component's own binding, back
}

// The zoom changed on a page over the pager (2026-12-29): the window keeps its
// pixels, so the screen is other dp, and the pager is hidden meanwhile.
DIL_TEST(ScaleChange, a_pager_covered_meanwhile_is_on_its_page)
{
    using P = ui::ScaleCovered;
    for (const float zoom : { 1.25f, 0.8f })
    {
        Screen<P> s(at(1.0f));
        s.frames(80);
        DIL_EXPECT(near(s.find("#p1").rect().x, 0.0f));
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_cover(c); });
        s.frames(80);
        s.set_size(400.0f / zoom, 300.0f / zoom);   // the same pixels, in the same frame
        move_to(s, zoom);
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_uncover(c); });
        s.frames(80);
        const dil::Rect page = s.find("#p1").rect();
        DIL_EXPECT(near(page.x, 0.0f));
        DIL_EXPECT(near(page.w, 400.0f));
    }
}

DIL_TEST(ScaleChange, a_position_written_while_hidden_is_the_new_scales)
{
    using P = ui::ScaleHidden;
    Screen<P> s(at(1.0f));
    s.frames(3);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_write(c, 100.0); });
    s.frames(3);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_show(c, false); });
    s.frames(3);
    move_to(s, 2.0f);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_write(c, 250.0); });
    s.frames(3);
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_show(c, true); });
    s.frames(10);
    DIL_EXPECT(near((float)s->flickAt(), 250.0f));
    DIL_EXPECT(near(s.find("#mark").rect().x, 100.0f));   // (300 - 250) dp
}
