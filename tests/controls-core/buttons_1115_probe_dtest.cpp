// Every button-like control through the same gestures (buttons-1115-probe.dil):
// the controls review of 2026-11-15. The fourteen of them are separate files,
// most with their own copy of the press handling, so what one of them does
// with a tap is checked against what all of them do.
//
//   .\tests\controls-core\buttons-1115-dtest.ps1
#include "buttons-1115-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;
using B = ui::Ctl1115Buttons;

namespace {

// The probe's own order (its log(k), st(k), click(k)...).
struct Kind
{
    const char* id;
    const char* click;     // what a click says, after the press was let go
    const char* release;   // what letting go over it says
    const char* cancel;    // what a press taken away says
    bool        owns_drag; // a press dragged off is still its own (a swiped row)
};
const Kind kKinds[] = {
    { "ab", "c", "r", "x", false },    // AbstractButton
    { "bt", "c", "r", "x", false },    // Button
    { "tb", "c", "r", "x", false },    // ToolButton
    { "rb", "c", "r", "x", false },    // RoundButton
    { "db", "c", "r", "x", false },    // DelayButton (let go before it filled)
    { "cb", "tc", "r", "x", false },   // CheckBox
    { "rd", "tc", "r", "x", false },   // RadioButton
    { "sw", "tc", "r", "x", false },   // Switch
    { "cd", "tc", "r", "x", false },   // CheckDelegate
    { "idl", "c", "r", "x", false },   // ItemDelegate
    { "sd", "c", "r", "x", true },     // SwipeDelegate
    { "tn", "tc", "r", "x", false },   // TabButton
    { "mi", "cg", "r", "x", false },   // MenuItem: clicked, then triggered
    { "mbi", "c", "", "", false },     // MenuBarItem: clicked is all it says
};
const int kCount = (int)(sizeof(kKinds) / sizeof(kKinds[0]));

const dil::PointerDevice kMouse = dil::PointerDevice::Mouse;

struct Run
{
    Screen<B> s;
    Run() : s(opts()) { s.frames(3); }
    static dil::test::ScreenOptions opts()
    {
        dil::test::ScreenOptions o;
        o.scale = 1.0f;
        return o;
    }
    void at(int k, float& x, float& y)
    {
        const dil::Rect q = s.find(std::string("#") + kKinds[k].id).rect();
        x = q.x + q.w * 0.5f;
        y = q.y + q.h * 0.5f;
    }
    // Long enough since the last click that the next is no double.
    void fresh()
    {
        s.advance(700);
        s.call_with([](B& b, const dil::Ctx& c) { b.fn_clear(c); b.fn_uncheck(c); });
        s.frames(2);
    }
    std::string log(int k) { return s->fn_log(k); }
    bool pressed(int k) { return s->fn_st(k).compare(0, 6, "p=true") == 0; }
    void focus(int k) { s.call_with([k](B& b, const dil::Ctx& c) { b.fn_focus(c, k); }); s.frames(2); }
    void able(int k, bool on) { s.call_with([k, on](B& b, const dil::Ctx& c) { b.fn_able(c, k, on); }); s.frames(2); }
    void show(int k, bool on) { s.call_with([k, on](B& b, const dil::Ctx& c) { b.fn_show(c, k, on); }); s.frames(2); }
    void click(int k) { s.call_with([k](B& b, const dil::Ctx& c) { b.fn_click(c, k); }); s.frames(2); }
};

std::string said(const Kind&, const char* first, const char* then = "")
{
    return std::string(first) + then;
}

// The label under `it`: the Text that says "w".
const dil::Text* text_under(const dil::Item* it)
{
    // Hidden Texts are measures (a MenuItem's line and its width), not the label.
    if (!it || !it->visible)
        return nullptr;
    if (const dil::Text* t = dynamic_cast<const dil::Text*>(it))
        if (t->text == "w")   // not the Text a MenuItem measures its line with
            return t;
    if (const std::vector<dil::Item*>* kids = it->child_list())
        for (const dil::Item* k : *kids)
            if (const dil::Text* t = text_under(k))
                return t;
    return nullptr;
}

}   // namespace

DIL_TEST(Ctl1115Buttons, a_tap_and_a_click_say_the_same_on_all_of_them)
{
    Run r;
    for (int k = 0; k < kCount; ++k)
    {
        const Kind& kind = kKinds[k];
        float x, y;
        r.at(k, x, y);
        r.fresh();
        r.s.tap(x, y);
        r.s.frames(2);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + said(kind, kind.release, kind.click));

        r.fresh();
        r.s.hover(x, y);
        r.s.press(0, x, y, kMouse);
        r.s.frames(2);
        DIL_EXPECT(r.pressed(k));
        r.s.release(0, x, y, kMouse);
        r.s.frames(2);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + said(kind, kind.release, kind.click));
        r.s.hover(390.0f, 890.0f);
        r.s.frames(2);
    }
}

// A mouse resting anywhere in the window is told about again every frame, and
// that pass said "the mouse is not over you" to an area a FINGER was holding:
// containsMouse went false a frame into the press, so `pressed` dropped, a
// DelayButton never filled, autoRepeat never ran, and the release said
// canceled and then clicked (a laptop with a touch screen; a phone with a
// mouse plugged in).
DIL_TEST(Ctl1115Buttons, a_finger_presses_while_a_mouse_rests_elsewhere)
{
    Run r;
    r.s.hover(390.0f, 890.0f);
    r.s.frames(2);
    for (int k = 0; k < kCount; ++k)
    {
        const Kind& kind = kKinds[k];
        float x, y;
        r.at(k, x, y);
        r.fresh();
        r.s.press(1, x, y);
        r.s.frames(4);
        DIL_EXPECT(r.pressed(k));                                        // false after the first frame
        r.s.release(1, x, y);
        r.s.frames(3);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k),
                           std::string(kind.id) + ":" + said(kind, kind.release, kind.click));   // "xc"
    }
    // ...and a DelayButton held by that finger fills and says so.
    float x, y;
    r.at(4, x, y);
    r.fresh();
    r.s.press(1, x, y);
    r.s.advance(600);   // its delay is 300
    DIL_EXPECT(r.log(4).find('a') != std::string::npos);
    r.s.release(1, x, y);
    r.s.frames(2);
}

DIL_TEST(Ctl1115Buttons, a_press_taken_away_is_canceled_on_all_of_them)
{
    Run r;
    for (int k = 0; k < kCount; ++k)
    {
        const Kind& kind = kKinds[k];
        float x, y;
        r.at(k, x, y);

        // Let go far off it.
        if (!kind.owns_drag)
        {
            r.fresh();
            r.s.press(1, x, y);
            r.s.frames(2);
            r.s.move(1, x + 300.0f, y + 300.0f);
            r.s.frames(2);
            DIL_EXPECT(!r.pressed(k));
            r.s.release(1, x + 300.0f, y + 300.0f);
            r.s.frames(2);
            DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + kind.cancel);
        }

        // The host takes the press away.
        r.fresh();
        r.s.press(1, x, y);
        r.s.frames(2);
        r.s.cancel_input();
        r.s.frames(2);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + kind.cancel);

        // Disabled under the finger.
        r.fresh();
        r.s.press(1, x, y);
        r.s.frames(2);
        r.able(k, false);
        DIL_EXPECT(!r.pressed(k));
        r.s.release(1, x, y);
        r.s.frames(2);
        r.able(k, true);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + kind.cancel);

        // Hidden under the finger: it kept `pressed` while it was not there,
        // and letting go where it had been clicked it.
        r.fresh();
        r.s.press(1, x, y);
        r.s.frames(2);
        r.show(k, false);
        DIL_EXPECT(!r.pressed(k));                                       // true
        r.s.release(1, x, y);
        r.s.frames(2);
        r.show(k, true);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + kind.cancel);   // "rc"
    }
}

DIL_TEST(Ctl1115Buttons, space_and_click_do_what_a_tap_does)
{
    Run r;
    for (int k = 0; k < kCount; ++k)
    {
        const Kind& kind = kKinds[k];

        // Space: held it shows pressed, let go it says what a tap's release
        // does -- released, then the click (the keyReleaseEvent is its
        // handleRelease; until the second review of 2026-11-15 Space said
        // only the click). A MenuItem and a
        // MenuBarItem take the keyboard through the row or button inside
        // them (forceActiveFocus stopped at the holder: Space did nothing).
        r.fresh();
        r.focus(k);
        r.s.key_down(dil::keys::Key_Space, 0, " ");
        r.s.frames(2);
        DIL_EXPECT(r.pressed(k));
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":");
        r.s.key_up(dil::keys::Key_Space, 0, " ");
        r.s.frames(2);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + said(kind, kind.release, kind.click));

        // Return clicks a push button, as a desktop's does (controls review
        // 2026-12-25d; it was no button's key) -- not one that is checked
        // and unchecked, nor a row whose Return is its menu's or its own.
        r.fresh();
        r.s.key(dil::keys::Key_Return);
        r.s.frames(2);
        const std::string id = kind.id;
        const bool push = id == "ab" || id == "bt" || id == "tb" || id == "rb" || id == "db" || id == "idl"
                          || id == "sd";   // (a SwipeDelegate: controls audit 2026-12-31b)
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + (push ? kind.click : ""));

        // click(): every one of them has it (RoundButton, DelayButton,
        // TabButton, SwipeDelegate and MenuBarItem had none), and a disabled
        // one's does nothing.
        r.fresh();
        r.click(k);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":" + kind.click);
        r.fresh();
        r.able(k, false);
        r.click(k);
        float x, y;
        r.at(k, x, y);
        r.s.tap(x, y);
        r.s.frames(2);
        DIL_EXPECT_COMPARE(std::string(kind.id) + ":" + r.log(k), std::string(kind.id) + ":");
        r.able(k, true);
    }
}

// `MenuItem { onClicked: ... }`, as a screen brought over from the reference writes it:
// a MenuItem had no `clicked`, so that was every element's plain tap handler,
// which never heard anything behind the row's own press.
DIL_TEST(Ctl1115Buttons, a_menu_item_says_clicked_before_triggered)
{
    Run r;
    float x, y;
    r.at(12, x, y);
    r.fresh();
    r.s.tap(x, y);
    r.s.frames(2);
    DIL_EXPECT_COMPARE(r.log(12), std::string("rcg"));                   // "rg"
}

// A weight past Medium given to a button that wraps a Button: its
// `font.bold` was a plain false, which the Button inside took for "written
// false" and drew the label at 400.
DIL_TEST(Ctl1115Buttons, a_wrapped_button_keeps_its_font_weight)
{
    Run r;
    const char* ids[] = { "#heavyRound", "#heavyDelay", "#heavyItem" };
    for (const char* id : ids)
    {
        const dil::Text* t = text_under(r.s.find(id).item());
        DIL_EXPECT(t != nullptr);
        if (t)
            DIL_EXPECT_COMPARE(std::string(id) + ":" + std::to_string(t->font_weight), std::string(id) + ":700");   // 400
    }
}
