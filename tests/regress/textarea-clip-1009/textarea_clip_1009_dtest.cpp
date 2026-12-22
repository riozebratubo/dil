// TextArea clip probe (2026-10-09): a short TextArea's scrolled text must stay
// inside its box. The selection's rectangles stand in for the glyphs (a
// headless grab draws none). See textarea-clip-1009.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir textarea-clip-1009 -Dil textarea-clip-1009.dil -Cpp textarea_clip_1009_dtest.cpp
#include "textarea-clip-1009.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdlib.h>

#include <algorithm>
#include <string>

using dil::test::Screen;
using Probe = ui::TextAreaClip1009;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 820.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

std::string num(float v) { return std::to_string(v); }

// How many pixels of a rect are the selection's magenta (ff00ff, give or take).
int magenta(const dil::test::Bitmap& b, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = std::max(0, y0); y < std::min(y1, b.h); ++y)
        for (int x = std::max(0, x0); x < std::min(x1, b.w); ++x)
        {
            const uint8_t* p = &b.rgba[((size_t)y * b.w + x) * 4];
            if (p[0] > 200 && p[1] < 80 && p[2] > 200)
                ++n;
        }
    return n;
}

// How many pixels of a rect differ by 12 or more between two grabs.
int rect_changed(const dil::test::Bitmap& a, const dil::test::Bitmap& b, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = std::max(0, y0); y < std::min(y1, std::min(a.h, b.h)); ++y)
        for (int x = std::max(0, x0); x < std::min(x1, std::min(a.w, b.w)); ++x)
        {
            const uint8_t* p = &a.rgba[((size_t)y * a.w + x) * 4];
            const uint8_t* q = &b.rgba[((size_t)y * b.w + x) * 4];
            int d = 0;
            for (int i = 0; i < 3; ++i)
                d = std::max(d, abs((int)p[i] - (int)q[i]));
            if (d >= 12)
                ++n;
        }
    return n;
}

void check_one(const char* id, bool outerScroll, bool dialog = false, float (*inset)(Screen<Probe>&) = nullptr)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    if (dialog) { s.call(&Probe::fn_openDialog); s.settle(); }
    s.call(&Probe::fn_fill);
    s.frames(5);
    dil::Rect ta = s.find(std::string("#") + id).rect();
    // A view filled by an area: the box -- and where the text must stop -- is
    // topInset below the view's top (the floated label's room).
    const float in = inset ? inset(s) : 0.0f;
    EXPECT2(!inset || in > 1.0f || !ui::Theme::textFieldFloatingLabel(), std::string(id) + ": the area has a top inset (" + num(in) + ")");
    ta.y += in; ta.h -= in;
    // The text stops this far inside the box's top and bottom edges (the
    // smaller padding: textFieldPaddingY), and so does the bar.
    const int gap = (int)ui::Theme::textFieldPaddingY();
    dil::test::Bitmap before = s.grab();
    EXPECT2(before.ok(), "the screen grabs");
    const int inside0 = magenta(before, (int)ta.x, (int)ta.y, (int)(ta.x + ta.w), (int)(ta.y + ta.h));
    EXPECT2(inside0 > 100, std::string(id) + ": the selection shows inside the box (" + num((float)inside0) + " px)");
    const int above0 = magenta(before, (int)ta.x, (int)ta.y - 70, (int)(ta.x + ta.w), (int)ta.y - 1);
    const float cx = ta.x + ta.w * 0.5f, cy = ta.y + ta.h * 0.5f;
    for (int i = 0; i < 6; ++i)
        s.wheel(cx, cy, 0.0f, -1.0f);
    s.frames(10);
    dil::test::Bitmap during = s.grab();
    // A missing golden writes "<stem>.actual.png": the picture to look at.
    if (getenv("CLIP_SHOTS"))
        (void)during.matches(std::string(getenv("CLIP_SHOTS")) + "/" + id + ".png");
    dil::Rect ta2 = s.find(std::string("#") + id).rect();
    ta2.y += in; ta2.h -= in;
    EXPECT2(!outerScroll || ta2.y == ta.y, std::string(id) + ": the page did not move (" + num(ta.y) + " -> " + num(ta2.y) + ")");
    const int above = magenta(during, (int)ta2.x, (int)ta2.y - 70, (int)(ta2.x + ta2.w), (int)ta2.y - 1);
    const int below = magenta(during, (int)ta2.x, (int)(ta2.y + ta2.h) + 1, (int)(ta2.x + ta2.w), (int)(ta2.y + ta2.h) + 70);
    // Inside the box, the gap along its top and bottom edges stays clear.
    const int gapTop = magenta(during, (int)ta2.x, (int)ta2.y + 1, (int)(ta2.x + ta2.w), (int)ta2.y + gap - 1);
    const int gapBot = magenta(during, (int)ta2.x, (int)(ta2.y + ta2.h) - gap + 1, (int)(ta2.x + ta2.w), (int)(ta2.y + ta2.h) - 1);
    EXPECT2(gapTop == 0 && gapBot == 0, std::string(id) + ": the text is cut " + num((float)gap)
            + " inside the box's edges: " + num((float)gapTop) + " px in the top gap, " + num((float)gapBot) + " in the bottom one");
    // The bar shows while the text moves, and only within that same span.
    const int bx0 = (int)(ta2.x + ta2.w) - 12, bx1 = (int)(ta2.x + ta2.w) - 1;
    const int barMid = rect_changed(before, during, bx0, (int)ta2.y + gap + 2, bx1, (int)(ta2.y + ta2.h) - gap - 2);
    const int barTop = rect_changed(before, during, bx0, (int)(ta2.y - in) + 1, bx1, (int)ta2.y + gap - 2);
    const int barBot = rect_changed(before, during, bx0, (int)(ta2.y + ta2.h) - gap + 2, bx1, (int)(ta2.y + ta2.h) - 1);
    EXPECT2(barMid >= 10, std::string(id) + ": the bar shows while the text moves (" + num((float)barMid) + " px)");
    EXPECT2(barTop == 0 && barBot == 0, std::string(id) + ": the bar stays within the text's span: "
            + num((float)barTop) + " px above it, " + num((float)barBot) + " below");
    EXPECT2(above == 0 && above0 == 0, std::string(id) + ": nothing of the text above the box after scrolling: "
            + num((float)above) + " px (before " + num((float)above0) + ")");
    EXPECT2(below == 0, std::string(id) + ": nothing of the text below the box: " + num((float)below) + " px");
    // A touch drag too, which goes through the Flickable's finger.
    s.swipe_at(cx, cy, 0.0f, -60.0f);
    s.frames(10);
    dil::test::Bitmap dragged = s.grab();
    dil::Rect ta3 = s.find(std::string("#") + id).rect();
    ta3.y += in; ta3.h -= in;
    const int above2 = magenta(dragged, (int)ta3.x, (int)ta3.y - 70, (int)(ta3.x + ta3.w), (int)ta3.y - 1);
    EXPECT2(above2 == 0, std::string(id) + ": nothing above after a drag: " + num((float)above2) + " px");
}

} // namespace

DIL_TEST(TextAreaClip, plain) { check_one("tao", false); }
DIL_TEST(TextAreaClip, in_a_column) { check_one("tac", false); }
DIL_TEST(TextAreaClip, in_a_scroll_view_page) { check_one("tas", true); }
// The view is what scrolls, so the rect checked is the view's.
float tab_inset(Screen<Probe>& s) { return (float)s->tabInset(); }
float tad_inset(Screen<Probe>& s) { return (float)s->tadInset(); }
DIL_TEST(TextAreaClip, filling_a_scroll_view) { check_one("svb", false, false, tab_inset); }
DIL_TEST(TextAreaClip, filling_a_scroll_view_in_a_dialog) { check_one("svd", false, true, tad_inset); }
