// Keys.forwardTo, Keys.priority, Keys.onShortcutOverride, Shortcut chords and
// Shortcut.context, 2026-10-04.
//
//   .\tests\regress\keys-1004\keys-1004-dtest.ps1
#include "keys-1004.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;
namespace K = dil::keys;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    return o;
}

} // namespace

// An item's keys go on to the items forwardTo names, in order, while nobody
// accepts them; an item that accepts ends it, and what holds the holder hears
// only what none of them took.
DIL_TEST(Keys1004, forward_to_in_order_until_accepted)
{
    Screen<ui::Keys1004> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    // The forwards first, and only then holder's own handlers: the order
    // ("first process forwards"), which the
    // runtime follows since review 2026-11-11d. This test was written before
    // that and expected holder's handler first.
    s.key('A');   // fa takes it: holder's own handler never hears it
    EXPECT_COMPARE((int)s->holderN(), 0);
    EXPECT_COMPARE((int)s->aN(), 1);
    EXPECT_COMPARE((int)s->bN(), 0);
    EXPECT_COMPARE((int)s->outerN(), 0);

    s.key('B');   // fa declines, fb takes it
    EXPECT_COMPARE((int)s->holderN(), 0);
    EXPECT_COMPARE((int)s->aN(), 2);
    EXPECT_COMPARE((int)s->bN(), 1);
    EXPECT_COMPARE((int)s->outerN(), 0);

    s.key('C');   // nobody takes it: holder hears it, then what holds holder
    EXPECT_COMPARE((int)s->holderN(), 1);
    EXPECT_COMPARE((int)s->aN(), 3);
    EXPECT_COMPARE((int)s->bN(), 2);
    EXPECT_COMPARE((int)s->outerN(), 1);
}

// BeforeItem, the default: Keys hears the key first and the field still types
// it. AfterItem: the field types it and, having taken it, Keys never hears it.
DIL_TEST(Keys1004, priority_before_and_after_the_items_own_handling)
{
    Screen<ui::Keys1004> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.call(&ui::Keys1004::fn_focusBefore);
    s.advance(50);   // a focused field's cursor blinks: it never settles
    s.key('X', 0, "x");
    EXPECT_COMPARE((int)s->beforeN(), 1);
    EXPECT_COMPARE(s->beforeText(), std::string("x"));

    s.call(&ui::Keys1004::fn_focusAfter);
    s.advance(50);
    s.key('Y', 0, "y");
    EXPECT_COMPARE((int)s->afterN(), 0);
    EXPECT_COMPARE(s->afterText(), std::string("y"));

    // A key the field leaves alone does reach an AfterItem Keys.
    s.key(K::Key_F5);
    EXPECT_COMPARE((int)s->afterN(), 1);
}

// onShortcutOverride keeps a key from the Shortcuts and lets it through as a
// press; the same item lets other combinations reach their Shortcut.
DIL_TEST(Keys1004, shortcut_override_claims_a_key)
{
    Screen<ui::Keys1004> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.key('K', K::ControlModifier);
    EXPECT_COMPARE((int)s->shortK(), 0);
    EXPECT_COMPARE((int)s->kN(), 1);

    s.key('J', K::ControlModifier);
    EXPECT_COMPARE((int)s->singleN(), 1);
}

// Ctrl+M then Ctrl+C is one Shortcut and Ctrl+M then Ctrl+U another; either
// one half pressed does nothing.
DIL_TEST(Keys1004, chords_fire_on_the_last_press)
{
    Screen<ui::Keys1004> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.key('M', K::ControlModifier);
    EXPECT_COMPARE((int)s->chordN(), 0);
    EXPECT_COMPARE((int)s->chord2N(), 0);
    s.key('C', K::ControlModifier);
    EXPECT_COMPARE((int)s->chordN(), 1);
    EXPECT_COMPARE((int)s->chord2N(), 0);

    s.key('M', K::ControlModifier);
    s.key('U', K::ControlModifier);
    EXPECT_COMPARE((int)s->chordN(), 1);
    EXPECT_COMPARE((int)s->chord2N(), 1);

    // Ctrl+C alone is no part of it.
    s.key('C', K::ControlModifier);
    EXPECT_COMPARE((int)s->chordN(), 1);

    // Four presses; and the other sequence of the same Shortcut.
    s.key('Q', K::ControlModifier);
    s.key('A');
    s.key('B');
    EXPECT_COMPARE((int)s->chord3N(), 0);
    s.key('C');
    EXPECT_COMPARE((int)s->chord3N(), 1);
    s.key(K::Key_F7);
    EXPECT_COMPARE((int)s->chord3N(), 2);
}

// A sequence given up on: too long a wait, a press that does not carry it on,
// Escape. The press that did not carry it on is an ordinary press, Escape is
// taken.
DIL_TEST(Keys1004, chords_give_up)
{
    Screen<ui::Keys1004> s(opts());
    EXPECT2(s.settle(), "the screen settles");

    s.key('M', K::ControlModifier);
    s.advance(2000);
    s.key('C', K::ControlModifier);
    EXPECT_COMPARE((int)s->chordN(), 0);   // 1.5 s is the limit

    s.key('M', K::ControlModifier);
    s.key('X', 0, "x");                     // not the next press
    EXPECT_COMPARE((int)s->holderN() > 0, 1);   // it reached the item as a key
    s.key('C', K::ControlModifier);
    EXPECT_COMPARE((int)s->chordN(), 0);

    s.key('M', K::ControlModifier);
    s.key(K::Key_Escape);
    EXPECT_COMPARE((int)s->escN(), 0);      // Escape ended the sequence and went no further
    s.key(K::Key_Escape);
    EXPECT_COMPARE((int)s->escN(), 1);

    // A modifier on its way to the next press is not a press.
    s.key('M', K::ControlModifier);
    s.key(K::Key_Control);
    s.key('C', K::ControlModifier);
    EXPECT_COMPARE((int)s->chordN(), 1);
}

DIL_TEST(Keys1004, application_context_shortcut_fires)
{
    Screen<ui::Keys1004> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.key('L', K::ControlModifier);
    EXPECT_COMPARE((int)s->appN(), 1);
}
