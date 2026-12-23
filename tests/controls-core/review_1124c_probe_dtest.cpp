// Controls review 2026-11-24c (pass 41),
// with a real face so the Tumbler's rows draw ink.
// - Ctl1124cStack: pushing a page written before the one on top shows it
//   sliding in, and popping it shows it sliding out. Failed before the fix:
//   the box painted its pages in written order, so the page stayed under the
//   other for the whole move and then cut in (stack_place_pages, dil_nav.cpp).
// - Ctl1124cTumbler: a wrapping Tumbler written three rows on still draws ink
//   in its middle on the second frame of the spin. Failed before: rows faded
//   by their whole-number distance to currentIndex, which changed at once, so
//   the rows near the middle vanished while the view glided.
// - Ctl1124cHover: a finger press is not hover (`hovered` false, `pressed`
//   true); a mouse press over the control keeps `hovered`. Failed before: the
//   controls read MouseArea.containsMouse, true for any press, and the
//   Material styles flashed their whole hover veil on a tap.
// - Ctl1124cPopup: a Popup fades in over Theme.popupEnterDuration and out
//   over popupExitDuration, `opened` false at once on close (skipped in a
//   style whose popups come and go at once). Failed before: one frame each way.
// - Ctl1124cSnap: at 125% the same small rounded box at two sub-pixel places
//   draws the same pixels. Failed before: 23 px in one place, 24 in another.
//
//   .\tests\controls-core\review-1124c-dtest.ps1 [-Style fluent]
#include "review-1124c-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Bitmap;
using dil::test::Screen;

namespace {
void save_all() { dtest_bundle::save_fonts(); }
void restore_all() { dtest_bundle::restore_fonts(); }
} // namespace

DIL_TEST_SUITE_HOOKS(Ctl1124cStack, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124cTumbler, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124cHover, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124cPopup, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124cSnap, save_all, restore_all, nullptr, nullptr);

namespace r1124c {

using P = ui::Review1124c;
using S = Screen<P>;

static dil::test::ScreenOptions opts(float scale = 1.0f)
{
    static bool             tried = false;
    static dil::font::Face* face  = nullptr;
    if (!tried)
    {
        tried           = true;
        std::string dir = __FILE__;
        for (int up = 0; up < 3; ++up)
            dir = dir.substr(0, dir.find_last_of("/\\"));
        face = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str());
    }
    if (face)
        dil::font::set_default(face, 16.0f * scale);
    dil::test::ScreenOptions o;
    o.width  = 600.0f;
    o.height = 400.0f;
    o.scale  = scale;
    o.dt     = 1.0f / 60.0f;
    return o;
}

static void settle(S& s) { s.frames(60); }

// Pixels in `b` for which `pick` says yes.
template <typename F>
static int count(const Bitmap& b, F pick)
{
    int n = 0;
    for (int i = 0; i + 3 < (int)b.rgba.size(); i += 4)
        if (pick(b.rgba[i], b.rgba[i + 1], b.rgba[i + 2]))
            ++n;
    return n;
}

static bool green(int r, int g, int b) { return g > 200 && r < 60 && b < 60; }
static bool blue(int r, int g, int b) { return b > 200 && r < 60 && g < 60; }

DIL_TEST(Ctl1124cStack, earlierWrittenPageSlides)
{
    S s(opts());
    settle(s);
    s->set_cmd(1);   // push(c)
    s.frame();
    settle(s);
    DIL_VERIFY(count(s.grab("#stack"), blue) > 1000);

    s->set_cmd(2);   // push(b), written before c
    s.frames(3);
    const int in = count(s.grab("#stack"), green);
    DIL_VERIFY2(in > 0, "b does not show while it is pushed over c");
    settle(s);
    DIL_VERIFY(count(s.grab("#stack"), green) > 1000);

    s->set_cmd(3);   // pop(): b slides out over c
    s.frames(3);
    const Bitmap mid = s.grab("#stack");
    DIL_VERIFY2(count(mid, green) > 0, "b is gone at once when popped");
    DIL_VERIFY(count(mid, blue) > 0);
    settle(s);
    DIL_COMPARE(count(s.grab("#stack"), green), 0);
}

DIL_TEST(Ctl1124cTumbler, leavingRowStaysDrawn)
{
    S s(opts());
    settle(s);
    const dil::Rect r = s.find("#tu").rect();
    // The middle fifth (the current row's text), and how much of it differs
    // from its own corner (the style's background, light in every style).
    auto ink = [&] {
        const Bitmap b = s.grab().crop(dil::Rect{ r.x, r.y + r.h * 0.4f, r.w, r.h * 0.2f });
        const int R0 = b.rgba[0], G0 = b.rgba[1], B0 = b.rgba[2];
        return count(b, [&](int R, int G, int B) {
            return abs(R - R0) > 60 || abs(G - G0) > 60 || abs(B - B0) > 60;
        });
    };
    const int resting = ink();
    DIL_VERIFY(resting > 10);
    s->set_cmd(4);   // currentIndex 0 -> 3
    s.frames(2);
    DIL_VERIFY2(ink() > resting / 4, "the middle of the Tumbler is empty on the second frame of a spin");
}

DIL_TEST(Ctl1124cHover, fingerPressIsNotHover)
{
    S s(opts());
    settle(s);
    const dil::Rect r = s.find("#bt").rect();
    const float x = r.x + r.w * 0.5f, y = r.y + r.h * 0.5f;   // scale 1: px are dp
    s.press(1, x, y);
    DIL_VERIFY(s->btPressed());
    DIL_VERIFY2(!s->btHovered(), "a finger press reads as hovered");
    s.release(1, x, y);
    DIL_VERIFY(!s->btHovered());
    settle(s);

    const dil::PointerDevice m = dil::PointerDevice::Mouse;
    s.hover(x, y);
    DIL_VERIFY(s->btHovered());
    s.press(0, x, y, m);
    DIL_VERIFY(s->btPressed());
    DIL_VERIFY2(s->btHovered(), "a mouse press lost hover");
    s.release(0, x, y, m);
    DIL_VERIFY(s->btHovered());
}

DIL_TEST(Ctl1124cPopup, fadesInAndOut)
{
    S s(opts());
    if (s->enterMs() <= 0.0 || s->exitMs() <= 0.0)
        return;   // this style's popups come and go at once (simple)
    settle(s);
    // Inside the popup (x 350, y 200, 200 x 120 dp; scale 1), clear of its
    // rounded corners and its label.
    const dil::Rect in{ 400.0f, 260.0f, 140.0f, 50.0f };
    auto magenta = [](int r, int g, int b) { return r > 230 && b > 230 && g < 20; };
    // Magenta part faded into the window: red and blue alike, green well under.
    auto tinted  = [](int r, int g, int b) { return r > 190 && b > 190 && abs(r - b) < 16 && g >= 20 && g < r - 30; };
    const Bitmap before = s.grab().crop(in);

    s->set_cmd(5);
    s.frames(2);
    const Bitmap opening = s.grab().crop(in);
    DIL_VERIFY(s->popOpened());
    DIL_VERIFY2(count(opening, tinted) > 100, "no partly faded popup while it opens");
    settle(s);
    DIL_COMPARE(count(s.grab().crop(in), magenta), (int)(in.w * in.h));

    s->set_cmd(6);
    s.frames(2);
    DIL_VERIFY2(!s->popOpened(), "`opened` waits for the exit");
    DIL_VERIFY2(count(s.grab().crop(in), tinted) > 100, "no partly faded popup while it closes");
    settle(s);
    DIL_VERIFY2(s.grab().crop(in).rgba == before.rgba, "the popup is still drawn after its exit");
}

// The ink of a box (anything unlike the corner, the window's colour), cropped
// to its own bounds.
static Bitmap ink_of(const Bitmap& b)
{
    if (!b.ok())
        return Bitmap{};
    int x0 = b.w, y0 = b.h, x1 = -1, y1 = -1;
    for (int y = 0; y < b.h; ++y)
        for (int x = 0; x < b.w; ++x)
        {
            const uint8_t* p = &b.rgba[((size_t)y * b.w + x) * 4];
            if (abs(p[0] - b.rgba[0]) > 4 || abs(p[1] - b.rgba[1]) > 4 || abs(p[2] - b.rgba[2]) > 4)
            {
                x0 = x < x0 ? x : x0;
                y0 = y < y0 ? y : y0;
                x1 = x > x1 ? x : x1;
                y1 = y > y1 ? y : y1;
            }
        }
    if (x1 < x0)
        return Bitmap{};
    return b.crop(dil::Rect{ (float)x0, (float)y0, (float)(x1 - x0 + 1), (float)(y1 - y0 + 1) });
}

DIL_TEST(Ctl1124cSnap, smallRoundedBoxSameEverywhere)
{
    S s(opts(1.25f));
    settle(s);
    const Bitmap all = s.grab();
    auto around = [&](const char* sel) {
        const dil::Rect r = s.find(sel).rect();
        return ink_of(all.crop(dil::Rect{ r.x - 3.0f, r.y - 3.0f, r.w + 6.0f, r.h + 6.0f }));
    };
    const Bitmap a = around("#boxA"), b = around("#boxB");
    DIL_VERIFY(a.ok() && b.ok());
    DIL_COMPARE(a.w, b.w);
    DIL_COMPARE(a.h, b.h);
    DIL_VERIFY2(a.rgba == b.rgba, "the same box draws differently at another sub-pixel place");
}

} // namespace r1124c
