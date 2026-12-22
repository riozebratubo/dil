// A mouse on a TextInput and a TextEdit (text-mouse-1112-probe.dil)
// Quick 6.12's qquicktextinput.cpp / qquicktextcontrol.cpp and a desktop's own
// fields have it. From the review of 2026-11-12d; the comment beside a check is
// what DIL did before.
//
//   .\tests\runtime-input\text-mouse-1112-dtest.ps1
#include "text-mouse-1112-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "tests/regress/dtest_bundle.h"

#include <stdio.h>

#include <string>

using dil::test::Screen;

namespace {

using P = ui::TextMouse1112;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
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

// A real face: with none every letter is as wide as the next, and the narrow
// one a short drag has to pick is not narrow.
bool ready()
{
    static dil::font::Face* f = dil::font::load_file(repo("tests/data/fonts/opensans.ttf").c_str());
    DIL_EXPECT2(f != nullptr, "Open Sans loads from the repository");
    if (!f)
        return false;
    dil::font::set_default(f, 16.0f);
    return true;
}

const dil::PointerDevice kMouse = dil::PointerDevice::Mouse;
const float              kLineY = 25.0f;

void down(Screen<P>& s, float x, float y, uint8_t button = dil::kLeftButton)
{
    dil::input::press(0, x, y, s.now(), kMouse, button, 1.0f, s.session());
    s.frames(2);
}

void drag(Screen<P>& s, float x, float y)
{
    dil::input::move(0, x, y, s.now(), kMouse, 1.0f, s.session());
    s.frames(2);
}

void up(Screen<P>& s, float x, float y, uint8_t button = dil::kLeftButton)
{
    dil::input::release(0, x, y, s.now(), kMouse, button, s.session());
    s.frames(2);
}

// A click that the next one does not double.
void click(Screen<P>& s, float x, float y)
{
    down(s, x, y);
    up(s, x, y);
    s.idle(700);
    s.frames(2);
}

void shift(Screen<P>& s, bool held)
{
    dil::input::key(held, dil::keys::Key_Shift, held ? dil::keys::ShiftModifier : 0, "", false, s.now(), s.session());
    s.frames(2);
}

// Just right of where position `i` of the line starts: inside its letter.
float line_x(Screen<P>& s, int i)
{
    float x = 0.0f;
    s.call_with([&](P& p, const dil::Ctx& c) { x = (float)p.fn_lineX(c, i); });
    return x + 1.0f;
}

float page_x(Screen<P>& s, int i)
{
    float x = 0.0f;
    s.call_with([&](P& p, const dil::Ctx& c) { x = (float)p.fn_pageX(c, i); });
    return x + 1.0f;
}

float page_y(Screen<P>& s, int i)
{
    float y = 0.0f;
    s.call_with([&](P& p, const dil::Ctx& c) { y = (float)p.fn_pageY(c, i); });
    return y;
}

} // namespace

// The default face goes back when the suite ends, for the probes after it in
// tests\regress\dtest-run.ps1's bundle.
DIL_TEST_SUITE_HOOKS(TextMouse1112, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

// "alpha beta gamma delta": alpha 0..5, beta 6..10, gamma 11..16, delta 17..22.

// expected: mousePressEvent's `mark = modifiers & Shift`. The click moved the cursor
// and dropped the selection.
DIL_TEST(TextMouse1112, shift_click_extends_the_selection)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    click(s, line_x(s, 2), kLineY);
    DIL_EXPECT_COMPARE(s->lineCursor(), 2);
    shift(s, true);
    click(s, line_x(s, 8), kLineY);
    shift(s, false);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("pha be"));   // ""
    DIL_EXPECT_COMPARE(s->lineCursor(), 8);
    // ...and back over the anchor.
    shift(s, true);
    click(s, line_x(s, 0), kLineY);
    shift(s, false);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("al"));
    DIL_EXPECT_COMPARE(s->lineCursor(), 0);
}

// the mouseMoveEvent selects on every move; DIL waited for the drag threshold
// (8 dp), so one narrow letter could not be picked without overshooting.
DIL_TEST(TextMouse1112, a_short_drag_selects)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    const float a = line_x(s, 1), b = line_x(s, 2);   // the "l" of alpha, a few px wide
    DIL_VERIFY(b - a < 8.0f);
    down(s, a, kLineY);
    drag(s, b, kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("l"));   // ""
    up(s, b, kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("l"));
    s.idle(700);
    // A click that does not leave its letter selects nothing.
    down(s, line_x(s, 7), kLineY);
    drag(s, line_x(s, 7) + 1.0f, kLineY);
    up(s, line_x(s, 7) + 1.0f, kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string(""));
    DIL_EXPECT_COMPARE(s->lineCursor(), 7);
}

// expected: a press while the triple-click timer runs is selectAll(). The third
// click put the cursor back.
DIL_TEST(TextMouse1112, a_third_click_selects_the_line)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    const float x = line_x(s, 7);
    down(s, x, kLineY);
    up(s, x, kLineY);
    down(s, x, kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("beta"));
    up(s, x, kLineY);
    down(s, x, kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("alpha beta gamma delta"));   // ""
    up(s, x, kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("alpha beta gamma delta"));
    // A fourth starts over: the cursor.
    down(s, x, kLineY);
    up(s, x, kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string(""));
    DIL_EXPECT_COMPARE(s->lineCursor(), 7);
}

// In a TextEdit the third click takes the paragraph (
// StartOfBlock..EndOfBlock), not the newline after it.
DIL_TEST(TextMouse1112, a_third_click_selects_the_paragraph)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    const float x = page_x(s, 20), y = page_y(s, 20);   // in "five" of the second line
    down(s, x, y);
    up(s, x, y);
    down(s, x, y);
    DIL_EXPECT_COMPARE(s->pageSel(), std::string("five"));
    up(s, x, y);
    down(s, x, y);
    up(s, x, y);
    DIL_EXPECT_COMPARE(s->pageSel(), std::string("four five six"));   // ""
}

// A drag that follows a double click goes on by words and keeps the word it
// began with, as every desktop's fields do. It selected from the word's start
// to the pointer: dragged left, the word itself was let go.
DIL_TEST(TextMouse1112, a_drag_after_a_double_click_goes_by_words)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    const float x = line_x(s, 12);   // in "gamma"
    down(s, x, kLineY);
    up(s, x, kLineY);
    down(s, x, kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("gamma"));
    drag(s, line_x(s, 13), kLineY);                            // still inside the word
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("gamma"));
    drag(s, line_x(s, 8), kLineY);                             // into "beta"
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("beta gamma"));   // "ta "
    drag(s, line_x(s, 19), kLineY);                            // into "delta"
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("gamma delta"));  // "gamma de"
    up(s, line_x(s, 19), kLineY);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("gamma delta"));
}

// the editors take the left button alone (acceptedMouseButtons): a right
// click neither moves the cursor nor drops the selection a menu is about to
// copy, and it reaches what is under the field.
DIL_TEST(TextMouse1112, other_buttons_leave_the_field_alone)
{
    if (!ready())
        return;
    Screen<P> s(opts());
    s.settle();
    click(s, line_x(s, 2), kLineY);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_pick(c, 6, 10); });
    s.frames(2);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("beta"));
    down(s, line_x(s, 18), kLineY, dil::kRightButton);
    up(s, line_x(s, 18), kLineY, dil::kRightButton);
    s.idle(700);
    s.frames(2);
    DIL_EXPECT_COMPARE(s->lineSel(), std::string("beta"));   // ""
    DIL_EXPECT_COMPARE(s->rights(), 1);                      // 0
    DIL_EXPECT(s->lineFocus());
}
