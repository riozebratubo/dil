// A wheel that comes in parts of a notch, the time picker's spin boxes, and a
// CodeView's tabs (wheel-1115-probe.dil): the third controls review of
// 2026-11-15.
//
//   .\tests\controls-core\wheel-1115-dtest.ps1
#include "wheel-1115-probe.dil.h"

#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using C = ui::Ctl1115Wheel;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 700.0f;
    o.height = 700.0f;
    o.scale  = 1.0f;
    return o;
}

struct Run
{
    Screen<C> s{ opts() };

    Run() { s.frames(3); }

    // The wheel over a control's middle, `n` times `part` of a notch.
    void wheel(const char* sel, float part, int n = 1)
    {
        const dil::Rect r = s.find(sel).rect();
        for (int i = 0; i < n; ++i)
            s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, part);
    }
    void wheel_all(float part, int n = 1)
    {
        for (const char* sel : { "#spin", "#combo", "#tumbler", "#tabs" })
            wheel(sel, part, n);
        s.advance(600);
    }
    // What the page says, and its log emptied for the next step.
    std::string take()
    {
        std::string st;
        s.call_with([&st](C& c, const dil::Ctx& x) { st = c.fn_state(); c.fn_clear(x); });
        return st;
    }
    std::string time()
    {
        std::string st;
        s.call_with([&st](C& c, const dil::Ctx& x) { st = c.fn_time(); c.fn_clear(x); });
        return st;
    }
};

}   // namespace

// A touchpad hands the wheel over as many small parts of a notch. Each part
// used to be a whole step: one stroke of two fingers ran a SpinBox ten values
// on and a ComboBox to its last row. They are gathered into notches.
DIL_TEST(Ctl1115Wheel, parts_of_a_notch_are_gathered_into_steps)
{
    Run r;
    DIL_EXPECT_COMPARE(r.take(), std::string("5 3 3 3 "));

    // Nine tenths away from the person: nothing yet. The tenth: one step.
    r.wheel_all(0.1f, 9);
    DIL_EXPECT_COMPARE(r.take(), std::string("5 3 3 3 "));
    r.wheel_all(0.1f, 1);
    DIL_EXPECT_COMPARE(r.take(), std::string("6 2 2 2 va"));

    // ...and toward them, the same the other way.
    r.wheel_all(-0.25f, 4);
    DIL_EXPECT_COMPARE(r.take(), std::string("5 3 3 3 va"));
}

// A wheel's whole notch is still a step at once, and a SpinBox takes a fast
// wheel's several notches as that many.
DIL_TEST(Ctl1115Wheel, a_whole_notch_is_a_step)
{
    Run r;
    r.wheel_all(1.0f);
    DIL_EXPECT_COMPARE(r.take(), std::string("6 2 2 2 va"));
    r.wheel_all(-1.0f);
    DIL_EXPECT_COMPARE(r.take(), std::string("5 3 3 3 va"));
    r.wheel("#spin", 3.0f);
    DIL_EXPECT_COMPARE(r.take(), std::string("8 3 3 3 v"));
}

// A turn the other way starts over: half a notch one way is not owed to the
// way back.
DIL_TEST(Ctl1115Wheel, turning_back_drops_what_was_gathered)
{
    Run r;
    r.wheel_all(0.6f);
    r.wheel_all(-0.6f);
    DIL_EXPECT_COMPARE(r.take(), std::string("5 3 3 3 "));
    r.wheel_all(-0.6f);
    DIL_EXPECT_COMPARE(r.take(), std::string("4 4 4 4 va"));
}

// The time picker's keyboard mode: its two spin boxes go round the clock, as
// Up and Down on the hour and minute boxes do. They stopped at 12 and at 59.
DIL_TEST(Ctl1115Wheel, the_time_pickers_spin_boxes_go_round)
{
    Run r;
    DIL_EXPECT_COMPARE(r.time(), std::string("11:59 "));
    const dil::Rect h = r.s.find("#clock SpinBox:nth(0)").rect();
    const dil::Rect m = r.s.find("#clock SpinBox:nth(1)").rect();

    // The + at the right end of each. 11 AM up is 12 AM (the period is kept),
    // and up again is 1 AM.
    r.s.tap(h.x + h.w - 12.0f, h.y + h.h * 0.5f);
    r.s.advance(700);
    DIL_EXPECT_COMPARE(r.time(), std::string("0:59 e"));
    r.s.tap(h.x + h.w - 12.0f, h.y + h.h * 0.5f);
    r.s.advance(700);
    DIL_EXPECT_COMPARE(r.time(), std::string("1:59 e"));

    // 59 minutes up is 00, the hour left alone.
    r.s.tap(m.x + m.w - 12.0f, m.y + m.h * 0.5f);
    r.s.advance(700);
    DIL_EXPECT_COMPARE(r.time(), std::string("1:0 e"));
    r.s.tap(m.x + 12.0f, m.y + m.h * 0.5f);
    r.s.advance(700);
    DIL_EXPECT_COMPARE(r.time(), std::string("1:59 e"));
}

// A CodeView's tab runs to the next multiple of tabSize columns. Left to the
// Text, it ran to a stop 80 dp on: a line of tabs was wider than the room
// measured for it (its end could not be scrolled to), and the same line
// moved its columns once it was cut into coloured pieces.
DIL_TEST(Ctl1115Wheel, a_code_views_tabs_are_columns)
{
    Run r;
    const float room = (float)r.s->fn_rowWidth();

    float widest = 0.0f, plain_end = 0.0f, dyed_end = 0.0f;
    for (const dil::test::Found& f : r.s.find_all("#code Text"))
    {
        const dil::Rect   b = f.rect();
        const std::string t = f.text();
        DIL_EXPECT(t.find('\t') == std::string::npos);
        if (t.size() > 40)
            widest = b.w;
        if (t == "ab  cd  ef")
            plain_end = b.x + b.w;
        if (t == "  ef")
            dyed_end = b.x + b.w;
    }
    // Four tabs are sixteen columns: the line fits the room made for it.
    DIL_EXPECT(widest > 0.0f);
    DIL_EXPECT(widest <= room);
    // The coloured line ends where the plain one does.
    DIL_EXPECT(plain_end > 0.0f);
    DIL_EXPECT_COMPARE(dyed_end, plain_end);
}

namespace {

// The first Text under `it` whose words start with `head`, and the widest
// button-high thing that says `word`.
dil::Item* text_starting(dil::Item* it, const std::string& head)
{
    if (!it)
        return nullptr;
    if (dynamic_cast<dil::Text*>(it) && dil::test::Found(it, head).text().rfind(head, 0) == 0)
        return it;
    // (a MessageDialog's detailedText is a read-only editor, so it can be copied)
    if (const auto* e = dynamic_cast<dil::TextInput*>(it); e && e->text().rfind(head, 0) == 0)
        return it;
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (dil::Item* k : *kids)
            if (dil::Item* f = text_starting(k, head))
                return f;
    return nullptr;
}

}   // namespace

// A MessageDialog whose detailedText is a long trace: the text scrolls between
// the title and the buttons. It was laid out at its whole height -- on under
// the buttons and out of the dialog -- and what did not fit could not be read.
DIL_TEST(Ctl1115Wheel, a_long_message_scrolls_above_its_buttons)
{
    Run r;
    r.s.call_with([](C& c, const dil::Ctx& x) { c.fn_tell(x); });
    r.s.advance(600);

    const dil::Rect card = dil::popup_top_frame();
    dil::Item* const content = dil::popup_for(&r.s->message().dlg()).content;
    dil::Item* const trace   = text_starting(content, "line 0 of the trace");
    dil::Item* const ok      = text_starting(content, "OK");
    DIL_VERIFY(trace != nullptr && ok != nullptr);

    // The dialog keeps to the screen, its buttons inside it.
    DIL_EXPECT(card.h <= 700.0f);
    const dil::Rect okAt = dil::test::Found(ok, "OK").rect();
    DIL_EXPECT(okAt.y + okAt.h <= card.y + card.h);

    // A finger drawn up the text moves it; the buttons stay.
    const float before = dil::test::Found(trace, "trace").rect().y;
    const float x = card.x + card.w * 0.5f, y = card.y + card.h * 0.5f;
    r.s.press(1, x, y);
    r.s.move(1, x, y - 20.0f);
    r.s.move(1, x, y - 100.0f);
    r.s.move(1, x, y - 200.0f);
    r.s.release(1, x, y - 200.0f);
    r.s.advance(1500);
    DIL_EXPECT(dil::test::Found(trace, "trace").rect().y < before - 150.0f);
    DIL_EXPECT_COMPARE(dil::test::Found(ok, "OK").rect().y, okAt.y);

    // ...and still answer.
    r.s.tap(okAt.x + okAt.w * 0.5f, okAt.y + okAt.h * 0.5f);
    r.s.advance(600);
    DIL_EXPECT_COMPARE(r.s->log(), std::string("A"));
}
