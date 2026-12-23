// Controls review 2026-11-25 (pass 43).
// - Ctl1125Swipe (#1): on a SwipeView's page, a finger or the mouse dragged
//   sideways moves a Slider, a RangeSlider, a Switch's knob, a Dial and a
//   SwipeDelegate's row, and the view stays on its page. Failed before: the
//   SwipeView took every one of those drags (the list hears each move first
//   and grabbed on the one past the threshold, before the control's
//   onPositionChanged set preventStealing).
// - Ctl1125Page (#1, #2, #4): in a page that scrolls up and down, a finger
//   dragged up a vertical Slider or a Dial moves it and not the page; up a
//   horizontal Slider it scrolls the page and leaves the slider. The wheel
//   over a SwipeView that runs sideways scrolls the page. A mouse pressed in
//   a TextArea below its text and dragged up selects, focuses and leaves the
//   page; a finger from there scrolls the page. Failed before: the page took
//   the vertical Slider and Dial; the SwipeView ate every notch (page +0);
//   the TextArea's drag dragged the page and selected nothing.
// - Ctl1125Rtl (#3, #5, #8): right to left, a TimePicker's hour box is still
//   left of its minute box; an editable ComboBox's text starts at the right;
//   a long ComboBox list scrolled to its end and back to the first row shows
//   that row where it was as the list opened (its top padding with it).
//   Failed before: minute first; the text at the left; the row
//   comboPopupPadding higher.
// - Ctl1125Dialog (#7): in a right-to-left language, Right moves the keyboard
//   to the dialog button on the right. Failed before: to the one on the left.
//
//   .\tests\controls-core\review-1125-dtest.ps1 [-Style simple]
#include "review-1125-probe.dil.h"
#include "../regress/dtest_bundle.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_focus.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_flick.h"
#include "dil/runtime/dil_reflect.h"

#include <math.h>
#include <stdio.h>
#include <string>

using dil::test::Screen;
using dil::PointerDevice;

namespace {
std::string g_lang;
void save_all()
{
    dtest_bundle::save_fonts();
    g_lang = dil::i18n::current_language();
}
void restore_all()
{
    dtest_bundle::restore_fonts();
    dil::i18n::set_language(g_lang.c_str());
}
} // namespace

DIL_TEST_SUITE_HOOKS(Ctl1125Swipe, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1125Page, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1125Rtl, save_all, restore_all, nullptr, nullptr);
DIL_TEST_SUITE_HOOKS(Ctl1125Dialog, save_all, restore_all, nullptr, nullptr);

namespace r1125 {

static void use_face()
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
        dil::font::set_default(face, 16.0f);
}

static dil::test::ScreenOptions opts(float w, float h)
{
    use_face();
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = 1.0f;
    o.dt     = 1.0f / 60.0f;
    return o;
}

// A press at (x, y), moved by (dx, dy) in ten steps a frame apart, held still
// (no fling) and let go.
template <class S>
static void drag(S& s, PointerDevice d, float x, float y, float dx, float dy)
{
    const int id = d == PointerDevice::Mouse ? 0 : 1;
    s.press(id, x, y, d);
    s.advance(30);
    for (int i = 1; i <= 10; ++i)
    {
        s.move(id, x + dx * i / 10.0f, y + dy * i / 10.0f, d);
        s.advance(16);
    }
    s.advance(300);
    s.release(id, x + dx, y + dy, d);
    s.advance(1500);
}

//-----------------------------------------------------------------------------

using PS = ui::Review1125Swipe;
using SS = Screen<PS>;

DIL_TEST(Ctl1125Swipe, controlsKeepSidewaysDrag)
{
    const char*  ids[] = { "sl", "rs", "sw", "dl", "sd" };
    const float  fx[]  = { 0.8f, 0.8f, 0.1f, 0.5f, 0.7f };
    for (int dev = 0; dev < 2; ++dev)
        for (int k = 0; k < 5; ++k)
        {
            const PointerDevice d = dev ? PointerDevice::Mouse : PointerDevice::Touch;
            SS s(opts(400.0f, 700.0f));
            s.frames(5);
            const dil::Rect r = s.find(std::string("#") + ids[k]).rect();
            const float     x = r.x + r.w * fx[k], y = r.y + r.h * 0.5f;
            // Left far enough for every one: the SwipeDelegate's row past half
            // way, so it stays open.
            drag(s, d, x, y, k == 4 ? -200.0f : -150.0f, 0.0f);
            const std::string what = std::string(dev ? "mouse " : "finger ") + ids[k];
            COMPARE(s->page(), 0);
            switch (k)
            {
            case 0: VERIFY2(s->slV() < 0.5, what + ": slider at " + std::to_string(s->slV())); break;
            case 1: VERIFY2(s->rsV() < 0.6, what + ": second handle at " + std::to_string(s->rsV())); break;
            case 2: VERIFY2(!s->swOn(), what + ": switch still on"); break;
            case 3: VERIFY2(fabs(s->dlV() - 0.5) > 0.05, what + ": dial at " + std::to_string(s->dlV())); break;
            default: VERIFY2(s->sdPos() < -0.5, what + ": row at " + std::to_string(s->sdPos())); break;
            }
        }
}

//-----------------------------------------------------------------------------

using PP = ui::Review1125Page;
using SP = Screen<PP>;

DIL_TEST(Ctl1125Page, verticalControlsKeepTheirDrag)
{
    for (int dev = 0; dev < 2; ++dev)
    {
        const PointerDevice d = dev ? PointerDevice::Mouse : PointerDevice::Touch;
        const char*         n = dev ? "mouse" : "finger";
        {
            SP s(opts(400.0f, 900.0f));
            s.frames(5);
            const dil::Rect r = s.find("#vs").rect();
            drag(s, d, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, -80.0f);
            VERIFY2(s->cy() < 1.0, std::string(n) + ": the page moved " + std::to_string(s->cy()) + " under a vertical slider");
            VERIFY2(s->vsV() > 0.6, std::string(n) + ": vertical slider at " + std::to_string(s->vsV()));
        }
        {
            SP s(opts(400.0f, 900.0f));
            s.frames(5);
            const dil::Rect r = s.find("#dv").rect();
            drag(s, d, r.x + r.w * 0.8f, r.y + r.h * 0.5f, 0.0f, -50.0f);
            VERIFY2(s->cy() < 1.0, std::string(n) + ": the page moved " + std::to_string(s->cy()) + " under a dial");
            VERIFY2(fabs(s->dvV() - 0.5) > 0.05, std::string(n) + ": dial at " + std::to_string(s->dvV()));
        }
    }
    // Across a horizontal slider, up and down is still the page's.
    SP s(opts(400.0f, 900.0f));
    s.frames(5);
    const dil::Rect r = s.find("#hs").rect();
    drag(s, PointerDevice::Touch, r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, -120.0f);
    VERIFY2(s->cy() > 60.0, "a finger up a horizontal slider moved the page " + std::to_string(s->cy()));
    COMPARE_NEAR(s->hsV(), 0.5, 0.001);
}

DIL_TEST(Ctl1125Page, wheelOverSidewaysSwipeViewScrollsPage)
{
    SP s(opts(400.0f, 900.0f));
    s.frames(5);
    const dil::Rect r = s.find("#inner").rect();
    s.hover(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    s.advance(300);
    for (int k = 0; k < 2; ++k)
    {
        s.wheel(r.x + r.w * 0.5f, r.y + r.h * 0.5f, 0.0f, -1.0f);
        s.advance(30);
    }
    s.advance(1500);
    VERIFY2(s->cy() > 20.0, "the wheel over the SwipeView moved the page " + std::to_string(s->cy()));
    COMPARE(s->inPage(), 0);
}

DIL_TEST(Ctl1125Page, textAreaMouseBelowTheTextSelects)
{
    {
        SP s(opts(400.0f, 900.0f));
        s.frames(5);
        const dil::Rect r = s.find("#ta").rect();
        // Below the one line, dragged up onto it and along.
        drag(s, PointerDevice::Mouse, r.x + r.w * 0.8f, r.y + r.h * 0.8f, -150.0f, -130.0f);
        VERIFY2(s->cy() < 1.0, "a mouse drag in the TextArea moved the page " + std::to_string(s->cy()));
        VERIFY2(s->taFocus(), "the TextArea has no focus");
        VERIFY2(!s->taSel().empty(), "the drag selected nothing");
    }
    // A finger from the same place still scrolls the page.
    SP s(opts(400.0f, 900.0f));
    s.frames(5);
    const dil::Rect r = s.find("#ta").rect();
    drag(s, PointerDevice::Touch, r.x + r.w * 0.8f, r.y + r.h * 0.8f, 0.0f, -130.0f);
    VERIFY2(s->cy() > 60.0, "a finger in the TextArea moved the page " + std::to_string(s->cy()));
    VERIFY2(!s->taFocus(), "a finger scrolling the page focused the TextArea");
}

//-----------------------------------------------------------------------------

using PR = ui::Review1125Rtl;
using SR = Screen<PR>;

template <class T>
static T* first_of(dil::Item* it)
{
    if (!it)
        return nullptr;
    if (T* t = dynamic_cast<T*>(it))
        return t;
    if (const auto* kids = it->child_list())
        for (dil::Item* ch : *kids)
        if (T* t = first_of<T>(ch))
            return t;
    return nullptr;
}

DIL_TEST(Ctl1125Rtl, timePickerHourFirst)
{
    SR s(opts(600.0f, 700.0f));
    s.frames(5);
    const dil::Rect hour = s.find("text:'07'").rect();
    const dil::Rect min  = s.find("text:'00'").rect();
    VERIFY2(hour.x + hour.w <= min.x, "the hour at x " + std::to_string(hour.x) + ", the minute at " + std::to_string(min.x));
}

DIL_TEST(Ctl1125Rtl, editableComboTextAtTheStart)
{
    SR s(opts(600.0f, 700.0f));
    s.frames(5);
    dil::TextInput* t = first_of<dil::TextInput>(s.find("#ce").item());
    VERIFY(t != nullptr);
    if (!t)
        return;
    const dil::Rect at = t->position_to_rectangle(0);
    // Right to left the text runs from the right-hand end: its first letter
    // starts past the middle of the field.
    VERIFY2(at.x > t->frame.w * 0.5f, "the text starts at " + std::to_string(at.x) + " of " + std::to_string(t->frame.w));
}

static dil::Flickable* flick_under(dil::Item* it)
{
    if (!it)
        return nullptr;
    if (auto* f = dynamic_cast<dil::Flickable*>(it))
        return f;
    if (const auto* kids = it->child_list())
        for (dil::Item* ch : *kids)
            if (dil::Flickable* f = flick_under(ch))
                return f;
    return nullptr;
}

// How far the open list is scrolled, px (-1: no list). It is an overlay,
// outside the item tree: reached through the box's Popup, kept by the
// control's own address (combo_bar_1118's way).
static float list_offset(dil::Item* combo)
{
    dil::Component* comp = combo ? dil::component_of(combo) : nullptr;
    dil::Flickable* f    = comp ? flick_under(dil::popup_for(dynamic_cast<void*>(comp)).content) : nullptr;
    return f ? f->content_y() : -1.0f;
}

DIL_TEST(Ctl1125Rtl, comboListBackToTheTop)
{
    SR s(opts(600.0f, 700.0f));
    s.frames(5);
    // Opened with a click, as a desktop's: the open list has the arrows then.
    dil::Item*      cl = s.find("#cl").item();
    const dil::Rect r  = s.find("#cl").rect();
    s.press(0, r.x + r.w * 0.5f, r.y + r.h * 0.5f, PointerDevice::Mouse);
    s.release(0, r.x + r.w * 0.5f, r.y + r.h * 0.5f, PointerDevice::Mouse);
    s.advance(600);
    COMPARE_NEAR(list_offset(cl), 0.0f, 0.01);
    for (int i = 0; i < 15; ++i) { s.key(dil::keys::Key_Down); s.frames(2); }
    s.advance(300);
    VERIFY2(list_offset(cl) > 20.0f, "the list did not scroll to its end: " + std::to_string(list_offset(cl)));
    for (int i = 0; i < 15; ++i) { s.key(dil::keys::Key_Up); s.frames(2); }
    s.advance(600);
    // Back at the top, its padding showing again.
    COMPARE_NEAR(list_offset(cl), 0.0f, 0.01);
}

//-----------------------------------------------------------------------------

using PD = ui::Review1125Dialog;
using SD = Screen<PD>;

DIL_TEST(Ctl1125Dialog, rightKeyGoesRight)
{
    for (int rtl = 0; rtl < 2; ++rtl)
    {
        dil::i18n::set_language(rtl ? "ar" : "");
        SD s(opts(800.0f, 600.0f));
        s.frames(5);
        s.call_with([](PD& p, const dil::Ctx& c) { p.fn_openDialog(c); });
        s.advance(600);
        s.key(dil::keys::Key_Tab);
        s.frames(3);
        // The dialog's own tree, which holds the keyboard while it is up.
        dil::Item* top = dil::overlay::key_root();
        VERIFY(top != nullptr);
        if (!top)
            continue;
        dil::Item* a = dil::focus::active(*top);
        VERIFY(a != nullptr);
        if (!a)
            continue;
        const float from = a->frame.x;
        s.key(dil::keys::Key_Right);
        s.frames(3);
        dil::Item* b = dil::focus::active(*top);
        VERIFY(b != nullptr && b != a);
        if (!b)
            continue;
        // To the button on the right, or round to the left-hand end from the
        // right-most one.
        float most = a->frame.x;
        if (const auto* row = a->parent ? a->parent->child_list() : nullptr)
            for (dil::Item* ch : *row)
                if (ch->effective_visible())
                    most = ch->frame.x > most ? ch->frame.x : most;
        const bool last = a->frame.x >= most;
        VERIFY2(last ? b->frame.x < from : b->frame.x > from,
                std::string(rtl ? "right to left" : "left to right") + ": Right went from x " + std::to_string(from) +
                    " to " + std::to_string(b->frame.x) + (last ? " (from the right-most)" : ""));
        s.key(dil::keys::Key_Left);
        s.frames(3);
        VERIFY2(dil::focus::active(*top) == a, "Left did not come back");
    }
}

} // namespace r1125
