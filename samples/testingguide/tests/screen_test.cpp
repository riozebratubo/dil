// Steps 5 and 6 of docs/TESTING.md: the screen itself, driven headless from C++
// the way a person drives it on the phone -- taps, typing, keys -- on a
// virtual clock, and then picture checks against goldens in golden/.

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include "app_state.h"
#include "splitter.dil.h"

using dil::test::Screen;

// Every screen test gets a fresh in-memory database before the screen is
// made, so the screen's own Component.onCompleted (ensure_open) keeps it
// instead of opening the file the app uses.
struct SplitterScreen : dil::test::Fixture
{
    void init() override
    {
        ui::Theme::set_dark(false);
        VERIFY2(app::open(":memory:"), app::last_error());
    }
    void cleanup() override { app::close(); }
};

// ---- step 5: reading, tapping, typing ------------------------------------------

DIL_TEST_F(SplitterScreen, starts_asking_for_the_bill)
{
    Screen<ui::Splitter> s;
    s.settle();
    COMPARE(s->share(), "");                       // a DIL property reads as a method
    VERIFY(s.find("text:'Enter the bill'").visible());
    VERIFY(!s.find("#saveButton").enabled());      // nothing to save yet
}

DIL_TEST_F(SplitterScreen, typing_the_amount_shows_the_share)
{
    Screen<ui::Splitter> s;
    s.settle();
    s.tap("#amountField");   // focus, as a finger would
    s.type("12");            // one key event per character, as an IME sends them
    COMPARE(s->amount(), "12");
    COMPARE(s->share(), "6.60 each");
    VERIFY(s.find("text:'6.60 each'").visible());
    VERIFY(s.find("#saveButton").enabled());
}

DIL_TEST_F(SplitterScreen, backspace_edits_the_amount)
{
    Screen<ui::Splitter> s;
    s.settle();
    s.tap("#amountField");
    s.type("125");
    s.key(dil::keys::Key_Backspace);
    COMPARE(s->amount(), "12");
}

DIL_TEST_F(SplitterScreen, writing_a_property_from_the_test)
{
    Screen<ui::Splitter> s;
    s->set_amount("10");     // what a binding or a handler would write
    s->set_people(3);
    s.frame();               // ...and the frame that recomputes what reads them
    COMPARE(s->share(), "3.67 for 2, 3.66 for 1");
    COMPARE(s.find("#peopleBox").prop("value"), "3");   // the two-way binding wrote the SpinBox
}

DIL_TEST_F(SplitterScreen, the_spin_box_buttons_change_people)
{
    Screen<ui::Splitter> s;
    s->set_amount("12");
    s.settle();
    // The SpinBox's + is its right end: tap 12 dp in from that edge, its middle
    // height. A rect is screen px; tap(x, y) takes dp, so divide by the scale.
    const dil::Rect r     = s.find("#peopleBox").rect();
    const float     scale = 2.625f;   // ScreenOptions' default
    s.tap((r.x + r.w) / scale - 12.0f, (r.y + r.h * 0.5f) / scale);
    COMPARE(s->people(), 3);
    COMPARE(s->share(), "4.40 each");
}

DIL_TEST_F(SplitterScreen, saving_writes_the_database_and_emits)
{
    Screen<ui::Splitter> s;
    s.settle();
    auto saved = s.spy("billSaved");   // the screen's own signal
    VERIFY(saved->valid());

    s->set_amount("12.50");
    s.frame();
    s.tap("#saveButton");

    COMPARE(saved->count(), 1);
    COMPARE(saved->value(0, 0).as_int(), 1);   // emission 0, argument 0: the count
    COMPARE(app::bill_count(), 1);             // and it really is in the database
    COMPARE(app::total_cents(), 1250);
    VERIFY(s.find("text:'1 bill(s) saved'").visible());
}

DIL_TEST_F(SplitterScreen, calling_the_screens_functions)
{
    Screen<ui::Splitter> s;
    s->set_amount("8");
    s.frame();
    // A function with no arguments: call() runs it inside a real frame, with
    // the Ctx a handler would get, then a few frames more.
    s.call(&ui::Splitter::fn_saveBill);
    COMPARE(s->saved(), 1);

    // One that takes arguments or answers something: call_with().
    std::string text;
    s.call_with([&](ui::Splitter& x, const dil::Ctx& c) { text = x.fn_shareText(c, "100", 4, 0); });
    COMPARE(text, "25.00 each");
}

DIL_TEST_F(SplitterScreen, the_signal_reaches_cpp)
{
    // What an app's own C++ does to hear a DIL signal: <signal>_signal().connect().
    Screen<ui::Splitter> s;
    int heard = 0;
    s->billSaved_signal().connect([&](int count) { heard = count; });
    s->set_amount("5");
    s.frame();
    s.tap("#saveButton");
    COMPARE(heard, 1);
}

DIL_TEST_F(SplitterScreen, a_disabled_save_does_nothing)
{
    Screen<ui::Splitter> s;
    s.settle();
    auto saved = s.spy("billSaved");
    s.tap("#saveButton");   // enabled is false: the tap lands and is ignored
    COMPARE(saved->count(), 0);
    COMPARE(app::bill_count(), 0);
}

DIL_TEST_F(SplitterScreen, a_refused_save_shows_why)
{
    Screen<ui::Splitter> s;
    s->set_amount("0");      // parses, so Save is enabled; bills.qry refuses it
    s.settle();
    COMPARE(s->share(), "0.00 each");
    VERIFY(s.find("#saveButton").enabled());
    s.tap("#saveButton");
    COMPARE(app::last_error(), "require: a bill needs an amount");
    COMPARE(s->status(), "require: a bill needs an amount");
    COMPARE(app::bill_count(), 0);
}

DIL_TEST_F(SplitterScreen, a_wider_screen)
{
    // ScreenOptions: the size in dp and the density, as on another phone.
    // (Field by field: the tests build as C++17, which has no designated
    // initializers -- `{ .width = 600 }` does not compile under MSVC.)
    dil::test::ScreenOptions opts;
    opts.width  = 600;
    opts.height = 900;
    opts.scale  = 2.0f;
    Screen<ui::Splitter> s(opts);
    s.settle();
    const dil::Rect r = s.find("#amountField").rect();
    COMPARE_NEAR(r.w, (600.0f - 32.0f) * 2.0f, 1.0f);   // fill, less 16 dp padding each side
}

// ---- step 6: pictures ----------------------------------------------------------

// The default per-pixel tolerance, and no pixel allowed past it: every Screen
// starts from an empty glyph atlas, so a picture does not depend on which
// tests ran before it. Give max_px a few pixels only for a golden that has to
// match on more than one machine or renderer.
static const dil::test::MatchOptions kPictures{ 0.02, 0 };

// The empty form's golden was recorded on Windows: on the Mac one "l" stem of "Bill amount" lands a fraction of a
// pixel elsewhere -- one column of 36 pixels at the stem's edge, nothing else differs.
static const dil::test::MatchOptions kAcrossMachines{ 0.02, 40 };


DIL_TEST_F(SplitterScreen, picture_empty)
{
    Screen<ui::Splitter> s;
    s.settle();
    VERIFY(s.grab().matches("golden/splitter_empty.png", kAcrossMachines));
}

DIL_TEST_F(SplitterScreen, picture_filled)
{
    Screen<ui::Splitter> s;
    s->set_amount("10");
    s->set_people(3);
    s->set_tip(15);
    s.settle();
    VERIFY(s.grab().matches("golden/splitter_filled.png", kPictures));
    // Just one item's rect, cropped out of the same frame.
    VERIFY(s.grab("#shareLabel").matches("golden/splitter_share.png", kPictures));
}

DIL_TEST_F(SplitterScreen, picture_dark)
{
    ui::Theme::set_dark(true);
    Screen<ui::Splitter> s;
    s->set_amount("12");
    s.settle();
    VERIFY(s.grab().matches("golden/splitter_dark.png", kPictures));
    ui::Theme::set_dark(false);   // a global: leave it as the next test expects
}
