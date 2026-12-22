// Elastic scrolling probe (2026-10-09). See elastic-1009.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir elastic-1009 -Dil elastic-1009.dil -Cpp elastic_1009_dtest.cpp
#include "elastic-1009.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::ElasticProbe1009;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 840.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    return o;
}

std::string num(float v) { return std::to_string(v); }

// Presses at x,y and drags by dy in slow steps (no throw), leaving it held.
void pull(Screen<Probe>& s, float x, float y, float dy, dil::PointerDevice dev)
{
    s.press(0, x, y, dev);
    for (int i = 1; i <= 20; ++i)
        s.move(0, x, y + dy * (float)i / 20.0f, dev);
}

// The topmost row of the selection's magenta inside a rect, or -1.
int magenta_top(const dil::test::Bitmap& b, const dil::Rect& r)
{
    for (int y = std::max(0, (int)r.y); y < std::min(b.h, (int)(r.y + r.h)); ++y)
        for (int x = std::max(0, (int)r.x); x < std::min(b.w, (int)(r.x + r.w)); ++x)
        {
            const uint8_t* p = &b.rgba[((size_t)y * b.w + x) * 4];
            if (p[0] > 200 && p[1] < 80 && p[2] > 200)
                return y;
        }
    return -1;
}

} // namespace

// A finger pulls an elastic ScrollView past its start; let go, it springs back.
DIL_TEST(Elastic, finger_pulls_a_scroll_view_past_its_start_and_it_springs_back)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#sva").rect();
    pull(s, r.x + 100.0f, r.y + 40.0f, 120.0f, dil::PointerDevice::Touch);
    const float held = (float)s->svaOffset();
    EXPECT2(held < -5.0f, "pulled past the start under a finger: offset " + num(held));
    s.release(0, r.x + 100.0f, r.y + 160.0f, dil::PointerDevice::Touch);
    s.advance(1500);
    EXPECT2(fabsf((float)s->svaOffset()) < 0.5f, "sprang back to the start: offset " + num((float)s->svaOffset()));
}

// (2026-10-10) Held still past the start before it lifts, no frame is drawn
// meanwhile, and the first one after the lift spans the whole wait: taken in one
// step, the content snapped straight back instead of springing.
DIL_TEST(Elastic, a_finger_held_still_before_lifting_still_springs_back)
{
    for (int wait : { 150, 400, 1000 })
    {
        Screen<Probe> s(opts());
        EXPECT2(s.settle(), "the screen settles");
        const dil::Rect r = s.find("#sva").rect();
        pull(s, r.x + 100.0f, r.y + 40.0f, 120.0f, dil::PointerDevice::Touch);
        const float held = (float)s->svaOffset();
        EXPECT2(held < -20.0f, "pulled past the start: offset " + num(held));
        s.idle(wait);
        s.release(0, r.x + 100.0f, r.y + 160.0f, dil::PointerDevice::Touch);
        const float after = (float)s->svaOffset();
        EXPECT2(after < held * 0.5f,
                "held " + std::to_string(wait) + " ms: the frame after the lift is still well past the start, " +
                    num(after) + " of " + num(held));
        s.advance(1500);
        EXPECT2(fabsf((float)s->svaOffset()) < 0.5f, "and it springs the rest of the way: " + num((float)s->svaOffset()));
    }
}

// A finger's throw carries it past the end and it springs back.
DIL_TEST(Elastic, a_throw_overshoots_the_end_and_springs_back)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#sva").rect();
    s.call(&Probe::fn_nearSvaEnd);   // 70 short of the end, so a throw reaches it
    s.frames(3);
    s.swipe_at(r.x + 100.0f, r.y + 180.0f, 0.0f, -120.0f, 60);
    float most = 0.0f;
    for (int i = 0; i < 90; ++i)
    {
        s.frames(1);
        most = std::max(most, (float)s->svaOffset());
    }
    EXPECT2(most > 400.0f + 2.0f, "thrown past the end (400): reached " + num(most));
    s.advance(2000);
    EXPECT2(fabsf((float)s->svaOffset() - 400.0f) < 0.5f, "back at the end: " + num((float)s->svaOffset()));
}

// A mouse dragging the content pulls it past the start too (the desktop's
// lists bounce under the mouse); the wheel never goes past an end.
DIL_TEST(Elastic, mouse_drag_bounces_the_wheel_does_not)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#sva").rect();
    pull(s, r.x + 100.0f, r.y + 40.0f, 120.0f, dil::PointerDevice::Mouse);
    EXPECT2((float)s->svaOffset() < -5.0f, "a mouse pulls past the start: offset " + num((float)s->svaOffset()));
    s.release(0, r.x + 100.0f, r.y + 160.0f, dil::PointerDevice::Mouse);
    s.advance(1500);
    EXPECT2(fabsf((float)s->svaOffset()) < 0.5f, "and it springs back: " + num((float)s->svaOffset()));
    float least = 0.0f;
    for (int i = 0; i < 5; ++i)
    {
        s.wheel(r.x + 100.0f, r.y + 100.0f, 0.0f, 1.0f);   // up, towards the start
        least = std::min(least, (float)s->svaOffset());
    }
    s.frames(10);
    EXPECT2(least >= 0.0f && (float)s->svaOffset() >= 0.0f,
            "the wheel does not go past the start: least " + num(least));
}

// StopAtBounds turns it off.
DIL_TEST(Elastic, stop_at_bounds_turns_it_off)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#svs").rect();
    pull(s, r.x + 100.0f, r.y + 40.0f, 120.0f, dil::PointerDevice::Touch);
    EXPECT2((float)s->svsOffset() >= 0.0f, "a stiff view is not pulled past its start: " + num((float)s->svsOffset()));
    s.release(0, r.x + 100.0f, r.y + 160.0f, dil::PointerDevice::Touch);
}

// A TextArea's own text is elastic too; bounce: false stops it.
DIL_TEST(Elastic, a_text_area_bounces_unless_told_not_to)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_fill);
    s.frames(5);
    for (const char* id : { "#tae", "#tas" })
    {
        const bool elastic = std::string(id) == "#tae";
        const dil::Rect r = s.find(id).rect();
        const int rest = magenta_top(s.grab(), r);
        pull(s, r.x + 150.0f, r.y + 30.0f, 80.0f, dil::PointerDevice::Touch);
        const int held = magenta_top(s.grab(), r);
        s.release(0, r.x + 150.0f, r.y + 110.0f, dil::PointerDevice::Touch);
        s.advance(1500);
        const int after = magenta_top(s.grab(), r);
        if (elastic)
            EXPECT2(held > rest + 4, std::string(id) + ": the text is pulled down past its start: top "
                    + num((float)rest) + " -> " + num((float)held));
        else
            EXPECT2(held == rest, std::string(id) + ": bounce: false keeps the text at its start: top "
                    + num((float)rest) + " -> " + num((float)held));
        EXPECT2(after == rest, std::string(id) + ": back at rest afterwards: " + num((float)after) + " (was "
                + num((float)rest) + ")");
    }
}

// A TextArea in a scrolling page, at its start, dragged down: the page
// scrolls back, the area does not bounce.
DIL_TEST(Elastic, a_nested_area_at_its_end_hands_the_drag_to_the_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.call(&Probe::fn_fill);
    s.call(&Probe::fn_scrollPage);
    s.frames(5);
    EXPECT2(fabsf((float)s->pageOffset() - 150.0f) < 0.5f, "the page starts scrolled: " + num((float)s->pageOffset()));
    const dil::Rect r = s.find("#tan").rect();
    const int rest = magenta_top(s.grab(), r);
    pull(s, r.x + 150.0f, r.y + 30.0f, 60.0f, dil::PointerDevice::Touch);
    const dil::Rect r2 = s.find("#tan").rect();
    const int held = magenta_top(s.grab(), r2);
    EXPECT2((float)s->pageOffset() < 150.0f - 20.0f, "the page took the drag: offset " + num((float)s->pageOffset()));
    EXPECT2(held - (int)r2.y == rest - (int)r.y, "the area's text did not bounce inside it: top "
            + num((float)(rest - (int)r.y)) + " -> " + num((float)(held - (int)r2.y)));
    s.release(0, r.x + 150.0f, r.y + 90.0f, dil::PointerDevice::Touch);
}

// A zoomed graph on a SwipeView page (an app's profile editor), at its
// left end and dragged further, bounces -- it keeps the drag, and
// the page does not turn. (Only a TextArea's text hands off at its ends.)
DIL_TEST(Elastic, an_elastic_view_on_a_swipe_page_bounces_and_keeps_the_page)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    const dil::Rect r = s.find("#zoomed").rect();
    for (dil::PointerDevice dev : { dil::PointerDevice::Touch, dil::PointerDevice::Mouse })
    {
        const char* what = dev == dil::PointerDevice::Mouse ? "mouse" : "finger";
        s.press(0, r.x + 100.0f, r.y + 100.0f, dev);
        for (int i = 1; i <= 20; ++i)
            s.move(0, r.x + 100.0f + 150.0f * (float)i / 20.0f, r.y + 100.0f, dev);
        EXPECT2((float)s->zoomedX() < -5.0f, std::string(what) + ": pulled past its left end: contentX "
                + num((float)s->zoomedX()));
        s.release(0, r.x + 250.0f, r.y + 100.0f, dev);
        s.advance(1500);
        EXPECT2(s->swzPage() == 0, std::string(what) + ": the page did not turn: " + num((float)s->swzPage()));
        EXPECT2(fabsf((float)s->zoomedX()) < 0.5f, std::string(what) + ": sprang back: " + num((float)s->zoomedX()));
    }
}
