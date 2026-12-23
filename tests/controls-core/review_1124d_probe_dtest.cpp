// Controls review 2026-11-24d (pass 42),
// with a real face so text draws ink. Each holds in all six styles.
// - Ctl1124dStates: a ComboBox held by a finger looks unlike one at rest; a Dial
//   under the pointer, and held, looks unlike one at rest; a SwipeDelegate
//   under the pointer looks unlike one at rest. Failed before: 0 pixels each
//   (the box had no pressed look, DialFace never read pressed/hovered, the
//   SwipeDelegate's row was never told of the hover).
// - Ctl1124dBaseline: TextField, ComboBox and TextArea draw one line on the
//   same pixel rows at 100, 150 and 262.5 %. Failed before in the material
//   styles: the TextField's line 1 px lower (anchors.verticalCenter landed it
//   on a whole dp).
// - Ctl1124dFocus: the keyboard's focus on a checked CheckBox and a Slider
//   moves some pixel by 12/255 or more (material2's own look is a veil of
//   16-29, so no more is asked), an ItemDelegate's changes 100 pixels, and a
//   CheckBox's focus draws nothing over its label's text. Failed before:
//   simple's checked CheckBox 5/255 (a veil under the filled box),
//   cupertino's delegates 0 pixels (the ring outside the clipped row),
//   materialyou's ring crossed the label's first letter.
// - Ctl1124dPress: in the dark theme a finger press on a flat Button moves
//   some pixel by 8/255 or more from rest (Fluent's subtle fill is 9). Failed
//   before in simple (5: a black veil on a dark surface).
// - Ctl1124dHeight: a Button with no text is as tall as one with text.
//   Failed before in simple (20 dp beside 34).
// - Ctl1124dHandles: a long press on a TextInput shows handles drawn in its
//   selectionColor and a bar drawn in its text colour. Failed before: a fixed
//   purple (#7a5af0) and a fixed #30303a bar.
// - Ctl1124dToggle: a checked disabled Button and DelayButton differ from
//   unchecked disabled ones, and a highlighted checkable Button differs
//   checked and unchecked, in light and dark. Failed before: identical in all
//   six styles (disabled), in cupertino, fluent and materialyou (highlighted).
//
//   .\tests\controls-core\review-1124d-dtest.ps1 [-Style simple]
#include "review-1124d-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_text_edit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Bitmap;
using dil::test::Screen;

namespace {
bool g_dark = false;
void save_all()
{
    dtest_bundle::save_fonts();
    g_dark = ui::Theme::dark();
}
void restore_all()
{
    dtest_bundle::restore_fonts();
    ui::Theme::set_dark(g_dark);
}
} // namespace

DIL_TEST_SUITE_HOOKS(Ctl1124dStates, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124dBaseline, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124dFocus, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124dPress, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124dHeight, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124dHandles, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1124dToggle, save_all, restore_all, nullptr, nullptr);

namespace r1124d {

using P = ui::Review1124d;
using S = Screen<P>;
using dil::PointerDevice;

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
    o.height = 520.0f;
    o.scale  = scale;
    o.dt     = 1.0f / 60.0f;
    return o;
}

static void settle(S& s)
{
    s.frames(10);
    s.idle(2000);
    s.frames(10);
}

// How many pixels of `r` (px) differ by more than 1 between `a` and `b`, and
// the largest channel difference.
struct Diff
{
    int n = 0, worst = 0;
};
static Diff diff(const Bitmap& a, const Bitmap& b, const dil::Rect& r)
{
    Diff d;
    const int x0 = (int)r.x, y0 = (int)r.y, x1 = (int)(r.x + r.w), y1 = (int)(r.y + r.h);
    for (int y = y0 < 0 ? 0 : y0; y < y1 && y < a.h; ++y)
        for (int x = x0 < 0 ? 0 : x0; x < x1 && x < a.w; ++x)
        {
            const uint8_t* p = &a.rgba[((size_t)y * a.w + x) * 4];
            const uint8_t* q = &b.rgba[((size_t)y * b.w + x) * 4];
            int            m = 0;
            for (int k = 0; k < 3; ++k)
                m = abs(p[k] - q[k]) > m ? abs(p[k] - q[k]) : m;
            if (m > 1)
                ++d.n;
            d.worst = m > d.worst ? m : d.worst;
        }
    return d;
}

static dil::Rect grow(dil::Rect r, float by) { return dil::Rect{ r.x - by, r.y - by, r.w + by * 2, r.h + by * 2 }; }
static std::string said(const char* what, const Diff& d)
{
    return std::string(what) + ": " + std::to_string(d.n) + " px, worst " + std::to_string(d.worst);
}

DIL_TEST(Ctl1124dStates, pressAndHoverShow)
{
    const PointerDevice m = PointerDevice::Mouse;
    {
        // ComboBox: held by a finger (no hover), against at rest; released
        // off it, as a release on it opens the list.
        S s(opts());
        settle(s);
        const dil::Rect r    = s.find("#cb").rect();
        const float     x    = r.x + r.w * 0.3f, y = r.y + r.h * 0.5f;
        const Bitmap    rest = s.grab();
        s.press(1, x, y);
        s.advance(300);
        const Diff d = diff(s.grab(), rest, r);
        DIL_VERIFY2(d.n > 30 && d.worst >= 5, said("a held ComboBox looks as one at rest", d));
        s.release(1, x + 400.0f, y);
    }
    {
        // Dial: under the pointer, then held, against at rest.
        S s(opts());
        settle(s);
        const dil::Rect r    = s.find("#dial").rect();
        const Bitmap    rest = s.grab();
        s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
        s.advance(500);
        const Diff h = diff(s.grab(), rest, grow(r, 4.0f));
        DIL_VERIFY2(h.n > 20 && h.worst >= 5, said("a hovered Dial looks as one at rest", h));
        s.press(0, r.x + r.w * 0.5f, r.y + r.h * 0.5f, m);
        s.advance(300);
        const Diff p = diff(s.grab(), rest, grow(r, 4.0f));
        DIL_VERIFY2(p.n > 20 && p.worst >= 5, said("a held Dial looks as one at rest", p));
        s.release(0, r.x + r.w * 0.5f, r.y + r.h * 0.5f, m);
    }
    {
        // SwipeDelegate: under the pointer, against at rest.
        S s(opts());
        settle(s);
        const dil::Rect r    = s.find("#sw").rect();
        const Bitmap    rest = s.grab();
        s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
        s.advance(500);
        const Diff h = diff(s.grab(), rest, r);
        DIL_VERIFY2(h.n > 100, said("a hovered SwipeDelegate looks as one at rest", h));
    }
}

// The rows (px, from the box's top) on which `with` and `none` differ inside `r`.
static bool ink_rows(const Bitmap& with, const Bitmap& none, const dil::Rect& r, int& top, int& bottom)
{
    top = -1;
    bottom = -1;
    for (int y = (int)r.y; y < (int)(r.y + r.h); ++y)
        if (diff(with, none, dil::Rect{ r.x, (float)y, r.w, 1.0f }).n > 0)
        {
            if (top < 0)
                top = y - (int)r.y;
            bottom = y - (int)r.y;
        }
    return top >= 0;
}

DIL_TEST(Ctl1124dBaseline, oneLineSameRows)
{
    const float scales[] = { 1.0f, 1.5f, 2.625f };
    for (float sc : scales)
    {
        S s(opts(sc));
        settle(s);
        const Bitmap with = s.grab();
        s->set_t("");
        settle(s);
        const Bitmap none = s.grab();
        int t[3], b[3];
        const char* ids[] = { "#tf", "#tcb", "#ta" };
        for (int i = 0; i < 3; ++i)
            DIL_VERIFY2(ink_rows(with, none, s.find(ids[i]).rect(), t[i], b[i]), std::string("no ink in ") + ids[i]);
        const std::string at = " at " + std::to_string((int)(sc * 1000)) + "/1000: TextField " + std::to_string(t[0]) +
                               ".." + std::to_string(b[0]) + ", ComboBox " + std::to_string(t[1]) + ".." +
                               std::to_string(b[1]) + ", TextArea " + std::to_string(t[2]) + ".." + std::to_string(b[2]);
        DIL_VERIFY2(t[0] == t[1] && t[1] == t[2] && b[0] == b[1] && b[1] == b[2],
                    "one line of text on different rows" + at);
    }
}

DIL_TEST(Ctl1124dFocus, keyboardFocusShows)
{
    const char* ids[] = { "#chk", "#sl", "#del" };
    for (int dark = 0; dark < 2; ++dark)
        for (int i = 0; i < 3; ++i)
        {
            ui::Theme::set_dark(dark != 0);
            S s(opts());
            settle(s);
            const dil::Rect r    = s.find(ids[i]).rect();
            const Bitmap    rest = s.grab();
            s->set_cmd(i + 1);
            settle(s);
            const Bitmap focused = s.grab();
            const Diff   d       = diff(focused, rest, grow(r, 6.0f));
            const std::string what = std::string(ids[i]) + (dark ? " (dark)" : " (light)");
            if (i == 2)
                DIL_VERIFY2(d.n > 100, said((what + " shows no keyboard focus").c_str(), d));
            else
                DIL_VERIFY2(d.worst >= 12, said((what + " shows the keyboard's focus faintly").c_str(), d));
            if (i == 0)
            {
                // The label's ink box, from taking its text away, and what the
                // focus changed in it.
                s->set_t2("");
                settle(s);
                const Bitmap bare = s.grab();
                int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
                for (int y = (int)r.y; y < (int)(r.y + r.h); ++y)
                    for (int x = (int)r.x; x < (int)(r.x + r.w); ++x)
                        if (diff(focused, bare, dil::Rect{ (float)x, (float)y, 1.0f, 1.0f }).n > 0)
                        {
                            x0 = x < x0 ? x : x0;
                            y0 = y < y0 ? y : y0;
                            x1 = x > x1 ? x : x1;
                            y1 = y > y1 ? y : y1;
                        }
                DIL_VERIFY2(x1 >= x0, "no label ink");
                const dil::Rect label{ (float)x0, (float)y0, (float)(x1 - x0 + 1), (float)(y1 - y0 + 1) };
                // At rest with the label against focused with it, over the
                // label's box: no ring there. A veil may reach the first
                // letter (material's 48 dp halo, 17/255; material2's own
                // 40 dp halo, 43 in dark); a ring's rim is solid (materialyou's
                // crossed it at 155-201).
                const Diff over = diff(focused, rest, label);
                DIL_VERIFY2(over.worst < 80, said("the CheckBox's focus ring crosses its label", over));
            }
        }
}

DIL_TEST(Ctl1124dPress, flatPressShowsInDark)
{
    ui::Theme::set_dark(true);
    S s(opts());
    settle(s);
    const dil::Rect r    = s.find("#flat").rect();
    const Bitmap    rest = s.grab();
    const float     x = r.x + r.w * 0.5f, y = r.y + r.h * 0.5f;
    s.press(1, x, y);   // a finger: no hover in between
    s.advance(300);
    const Diff d = diff(s.grab(), rest, r);
    DIL_VERIFY2(d.worst >= 8, said("a press on a flat Button hardly shows in dark", d));
    s.release(1, x + 400.0f, y);
}

DIL_TEST(Ctl1124dHeight, emptyButtonAsTall)
{
    S s(opts());
    settle(s);
    const float a = s.find("#bEmpty").rect().h, b = s.find("#bText").rect().h;
    DIL_VERIFY2(a == b, "a Button with no text is " + std::to_string(a) + " px, one with text " + std::to_string(b));
}

static bool near(const uint8_t* p, uint32_t rgb, int tol)
{
    return abs(p[0] - (int)(rgb >> 16 & 0xFF)) <= tol && abs(p[1] - (int)(rgb >> 8 & 0xFF)) <= tol &&
           abs(p[2] - (int)(rgb & 0xFF)) <= tol;
}

DIL_TEST(Ctl1124dHandles, themedHandlesAndBar)
{
    S s(opts());
    settle(s);
    dil::TextInput* editor = dynamic_cast<dil::TextInput*>(s.find("#ti").item());
    DIL_VERIFY(editor != nullptr);
    const dil::Rect f = editor->drawn(editor->frame);
    s.press(1, f.x + 8.0f, f.y + f.h * 0.5f);
    s.frames(70);
    s.release(1, f.x + 8.0f, f.y + f.h * 0.5f);
    s.frames(3);
    DIL_VERIFY2(editor->handles_shown(), "a long press shows no handles");
    const Bitmap g = s.grab();

    const dil::Rect h = editor->drawn(editor->handle_rect(1));
    int green = 0, purple = 0;
    for (int y = (int)h.y; y < (int)(h.y + h.h) && y < g.h; ++y)
        for (int x = (int)h.x; x < (int)(h.x + h.w) && x < g.w; ++x)
        {
            const uint8_t* p = &g.rgba[((size_t)y * g.w + x) * 4];
            green += near(p, 0x20c040, 6);
            purple += near(p, 0x7a5af0, 6);
        }
    DIL_VERIFY2(green > 20 && purple == 0, "the handle is not drawn in selectionColor: " + std::to_string(green) +
                                               " px of it, " + std::to_string(purple) + " of the old purple");

    DIL_VERIFY2(editor->menu_shown(), "a long press shows no bar");
    const dil::Rect b = editor->drawn(editor->menu_rect(dil::TextInput::MenuAction::Copy));
    DIL_VERIFY(b.w > 4.0f && b.h > 4.0f);
    // Just inside its top edge, clear of the words and the rounded ends.
    const int      bx = (int)(b.x + b.w * 0.5f), by = (int)(b.y + 2.0f);
    const uint8_t* p  = &g.rgba[((size_t)by * g.w + bx) * 4];
    DIL_VERIFY2(near(p, 0x202020, 4), "the bar is not the field's ink: " + std::to_string(p[0]) + "," +
                                          std::to_string(p[1]) + "," + std::to_string(p[2]));
}

// Two same-sized controls compared pixel by pixel, each over its own rect.
static Diff pair(const Bitmap& g, const dil::Rect& a, const dil::Rect& b)
{
    Diff d;
    const int w = (int)(a.w < b.w ? a.w : b.w), h = (int)(a.h < b.h ? a.h : b.h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const uint8_t* p = &g.rgba[((size_t)((int)a.y + y) * g.w + (int)a.x + x) * 4];
            const uint8_t* q = &g.rgba[((size_t)((int)b.y + y) * g.w + (int)b.x + x) * 4];
            int            m = 0;
            for (int k = 0; k < 3; ++k)
                m = abs(p[k] - q[k]) > m ? abs(p[k] - q[k]) : m;
            if (m > 1)
                ++d.n;
            d.worst = m > d.worst ? m : d.worst;
        }
    return d;
}

DIL_TEST(Ctl1124dToggle, checkedStatesRead)
{
    for (int dark = 0; dark < 2; ++dark)
    {
        ui::Theme::set_dark(dark != 0);
        S s(opts());
        settle(s);
        const Bitmap      g  = s.grab();
        const std::string th = dark ? " (dark)" : " (light)";
        const Diff        a  = pair(g, s.find("#tgOnDis").rect(), s.find("#tgOffDis").rect());
        DIL_VERIFY2(a.n > 30 && a.worst >= 10, said(("a checked disabled Button looks unchecked" + th).c_str(), a));
        const Diff b = pair(g, s.find("#dlOnDis").rect(), s.find("#dlOffDis").rect());
        DIL_VERIFY2(b.n > 30 && b.worst >= 10, said(("a checked disabled DelayButton looks unchecked" + th).c_str(), b));
        const Diff c = pair(g, s.find("#hiOn").rect(), s.find("#hiOff").rect());
        DIL_VERIFY2(c.n > 30 && c.worst >= 20, said(("a highlighted Button looks the same checked" + th).c_str(), c));
    }
}

} // namespace r1124d
