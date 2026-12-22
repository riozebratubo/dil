// The DIL framework review of 2026-11-14c: each check failed before its fix.
// Built and run by tests\regress\dtest-run.ps1 (and by
// tests\regress\probes-material-bundle.ps1).
//
//   .\tests\regress\framework-1114c\framework-1114c-dtest.ps1
#include "framework-1114c.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
namespace K = dil::keys;

namespace {

dil::test::ScreenOptions opts(float w, float h)
{
    dil::test::ScreenOptions o;
    o.width  = w;
    o.height = h;
    o.scale  = 1.0f;
    return o;
}

} // namespace

// AnyKeyPressed asked whether the key's text starts at a space or later with
// a plain char: signed on x86, so the first byte of a letter past ASCII is
// negative and the key edited nothing there -- and did on arm, where a char
// is not signed.
DIL_TEST(R1114cTable, a_letter_past_ascii_edits_a_cell_too)
{
    Screen<ui::R1114cTable> s(opts(300.0f, 200.0f));
    DIL_EXPECT2(s.settle(), "the screen settles");
    s.tap(50.0f, 45.0f);   // row 1, column 0: the current cell
    s.advance(100);
    DIL_EXPECT_COMPARE((int)s->startN(), 0);

    s.type("x");
    s.advance(100);
    DIL_EXPECT_COMPARE((int)s->startN(), 1);
    s.key(K::Key_Escape);
    s.advance(100);
    DIL_EXPECT_COMPARE((int)s->endN(), 1);

    s.type("\xC3\xA9");   // e acute
    s.advance(100);
    DIL_EXPECT_COMPARE((int)s->startN(), 2);
    s.key(K::Key_Escape);
    s.advance(100);

    s.type("\xD0\xB6");   // a Cyrillic letter
    s.advance(100);
    DIL_EXPECT_COMPARE((int)s->startN(), 3);
    s.key(K::Key_Escape);
    s.advance(100);

    // What is not text edits nothing.
    s.key(K::Key_Tab);
    s.advance(100);
    DIL_EXPECT_COMPARE((int)s->startN(), 3);
}

// An alias's getter returned the field behind the property, where a read of
// the property answers otherwise: `drag` is a pointer (true for good), and
// Layout.fillWidth and LayoutMirroring.enabled are numbers that are -1 until
// something is written (true again). One side's padding or margin never given
// read as the marker that says so, -1e30, and a Flickable's contentHeight as
// the -1 of one never written.
DIL_TEST(R1114cSides, an_alias_and_a_side_read_what_the_property_is)
{
    using P = ui::R1114cSides;
    Screen<P> s(opts(200.0f, 100.0f));
    DIL_EXPECT2(s.settle(), "the screen settles");
    DIL_EXPECT2(!s->dragOn(), "nothing is being dragged");
    DIL_EXPECT2(!s->fills(), "Layout.fillWidth was not written");
    DIL_EXPECT2(!s->mirrored(), "nothing is mirrored");

    DIL_EXPECT_COMPARE(s->pad(), 6.0);      // the alias: padding, as no leftPadding was given
    DIL_EXPECT_COMPARE(s->left(), 6.0);     // ...and a binding
    DIL_EXPECT_COMPARE(s->bottom(), 1.0);   // one that was given is itself
    DIL_EXPECT_COMPARE(s->top(), 4.0);      // anchors.margins
    DIL_EXPECT_COMPARE(s->right(), 3.0);    // Layout.margins
    DIL_EXPECT_COMPARE(s->tall(), 300.0);   // what the Flickable holds, not the -1 of "not written"

    // What reads the side follows the padding it stands for...
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_repad(c, 9.0); });
    s.settle();
    DIL_EXPECT_COMPARE(s->pad(), 9.0);
    DIL_EXPECT_COMPARE(s->left(), 9.0);
    DIL_EXPECT_COMPARE(s->bottom(), 1.0);
    // ...until the side is given.
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_leftOnly(c, 2.0); });
    s.settle();
    DIL_EXPECT_COMPARE(s->pad(), 2.0);
    DIL_EXPECT_COMPARE(s->left(), 2.0);

    s.call_with([](P& p, const dil::Ctx& c) { p.fn_fill(c, true); });
    s.settle();
    DIL_EXPECT2(s->fills(), "Layout.fillWidth written true reads true");
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_fill(c, false); });
    s.settle();
    DIL_EXPECT2(!s->fills(), "...and false, false");
}

// Only a bar that shows could be hit, and hovering is a hit: `active: hovered
// || pressed` could not show a bar that had faded, and with it nothing else
// did. A mouse over a bar that asked for hovering reaches it faded or not
// (as the reference's, whose bar is clear but there); a press still wants one that shows.
DIL_TEST(R1114cBar, a_mouse_over_a_faded_bar_brings_it_back)
{
    Screen<ui::R1114cBar> s(opts(200.0f, 200.0f));
    s.frames(3);
    s.advance(3000);   // past its first showing
    DIL_EXPECT2(!s->barHovered(), "nothing is over the bar");
    DIL_EXPECT2(!s->barActive(), "the bar is at rest");

    s.hover(196.0f, 100.0f);
    s.advance(100);
    DIL_EXPECT2(s->barHovered(), "the mouse is over the bar");
    DIL_EXPECT2(s->barActive(), "...which is active for it");

    s.hover(60.0f, 100.0f);
    s.advance(100);
    DIL_EXPECT2(!s->barHovered(), "the mouse left");
    DIL_EXPECT2(!s->barActive(), "...and the bar is at rest again");
}

// MouseArea::propagate() took every handler of Kind::MouseArea under the
// point for an area's and read it as one -- a TextInput's press handler is of
// that kind too (as a MultiPointTouchArea's is), so with a text field under a
// click that is handed on, the field's own bytes were read as a MouseArea's
// `acceptedButtons` and handlers. Nothing came of it in this build (the bytes
// read as "no handler"), which is luck of the layout: this passes with and
// without the fix, and is here for the walk past what is not an area.
DIL_TEST(R1114cPropagate, a_click_handed_on_passes_what_is_not_an_area)
{
    Screen<ui::R1114cPropagate> s(opts(200.0f, 220.0f));
    s.frames(3);
    for (int round = 0; round < 3; ++round)
    {
        s.tap(100.0f, 35.0f);    // over the TextField
        s.frames(2);
        s.tap(100.0f, 80.0f);    // over the TextInput
        s.frames(2);
        s.tap(100.0f, 185.0f);   // over a MouseArea
        s.frames(2);
    }
    DIL_EXPECT_COMPARE((int)s->clicks(), 9);
    DIL_EXPECT_COMPARE((int)s->below(), 3);

    // A long press handed on over the field.
    s.press(1, 100.0f, 35.0f);
    s.advance(1200);
    s.release(1, 100.0f, 35.0f);
    s.frames(2);
    DIL_EXPECT_COMPARE((int)s->held(), 1);
}

// dilc made the object a property lives in (`keys`, `layer`, `drag`...) only
// for some ways of naming one: a read of Keys.enabled, of layer.* or of a
// clipRadius, a Behavior on a clipRadius or its on...Changed, a state changing
// Keys.enabled -- each on an element that wrote none -- went through a null
// pointer, and a read of an Accessible.* too: the screen crashed as it was
// made. And a state changing Layout.fillWidth kept "not written" as yes, so
// the element filled its layout whenever the state was NOT on.
DIL_TEST(R1114cGroups, a_property_behind_a_pointer_is_there_however_it_is_named)
{
    using P = ui::R1114cGroups;
    Screen<P> s(opts(200.0f, 120.0f));
    DIL_EXPECT2(s.settle(), "the screen is made, and settles");
    DIL_EXPECT2(s->keysOn(), "Keys are on unless said otherwise");
    DIL_EXPECT_COMPARE(s->corner(), 0.0);
    DIL_EXPECT2(!s->layered(), "no layer was asked for");
    DIL_EXPECT_COMPARE(s->said(), std::string());

    // Its preferred width, not its layout's: nothing said fillWidth.
    DIL_EXPECT_COMPARE(s->sideW(), 50.0);
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_go(c, true); });
    s.settle();
    DIL_EXPECT2(s->sideW() > 90.0, "in the state it fills: " + std::to_string(s->sideW()));
    bool keyed = true;
    s.call_with([&](P& p, const dil::Ctx&) { keyed = p.fn_keyedOn(); });
    DIL_EXPECT2(!keyed, "the state turned its Keys off");
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_go(c, false); });
    s.settle();
    DIL_EXPECT_COMPARE(s->sideW(), 50.0);
    s.call_with([&](P& p, const dil::Ctx&) { keyed = p.fn_keyedOn(); });
    DIL_EXPECT2(keyed, "...and out of it they are on again");

    const int before = s->clips();
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_round(c, 8.0); });
    s.advance(400);
    DIL_EXPECT2(s->clips() > before, "the corner's watcher ran as the Behavior moved it");
}
