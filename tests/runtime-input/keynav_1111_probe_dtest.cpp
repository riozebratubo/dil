// Keys, KeyNavigation and Keys.forwardTo
// (keynav-1111-probe.dil): the order a key is heard in, the way back a
// KeyNavigation link implies, and forwards before handlers. Each expectation
// is what is expected in the comparison of 2026-11-11d; the comment beside a
// check is what DIL said before.
//
//   .\tests\runtime-input\keynav-1111-dtest.ps1
#include "keynav-1111-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;
using namespace dil::keys;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    return o;
}

template <class T>
void go(Screen<T>& s, int k)
{
    s.call_with([&](T& p, const dil::Ctx& c) { p.fn_go(c, k); });
    s.frames(3);
}

template <class T>
void press(Screen<T>& s, int key)
{
    s.key(key);
    s.frames(2);
}

} // namespace

DIL_TEST(KeyNav1111, a_text_field_uses_the_key_before_key_navigation)
{
    using P = ui::KeyNav1111Field;
    Screen<P> s(opts());
    s.frames(4);
    const auto at = [&](int pos) {
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_at(c, pos); });
        s.frames(3);
    };

    at(1);
    press(s, Key_Left);
    DIL_EXPECT_COMPARE(s->cursor(), 0);            // 1: the key went to KeyNavigation.left
    DIL_EXPECT_COMPARE(s->fieldFocus(), true);     // false
    press(s, Key_Left);                            // nowhere left to go in the text
    DIL_EXPECT_COMPARE(s->beforeFocus(), true);

    at(2);
    press(s, Key_Right);
    DIL_EXPECT_COMPARE(s->cursor(), 3);            // 2
    DIL_EXPECT_COMPARE(s->fieldFocus(), true);     // false
    press(s, Key_Right);
    DIL_EXPECT_COMPARE(s->afterFocus(), true);

    // A key a one-line field has no use for goes straight on.
    at(1);
    press(s, Key_Down);
    DIL_EXPECT_COMPARE(s->afterFocus(), true);
    DIL_EXPECT_COMPARE(s->cursor(), 1);
}

DIL_TEST(KeyNav1111, keys_hear_a_key_before_key_navigation)
{
    using P = ui::KeyNav1111Order;
    Screen<P> s(opts());
    s.frames(4);

    // Keys written first, and not taking the key: heard, then focus moves.
    go(s, 0);
    press(s, Key_Right);
    DIL_EXPECT_COMPARE(s->log(), std::string("a "));   // "": KeyNavigation took it unheard
    DIL_EXPECT_COMPARE(s->toFocus(), true);

    // Keys written second, taking the key: focus stays.
    go(s, 1);
    press(s, Key_Right);
    DIL_EXPECT_COMPARE(s->log(), std::string("b "));
    DIL_EXPECT_COMPARE(s->toFocus(), false);

    // Both after the element: the one written first hears it first.
    go(s, 2);
    press(s, Key_Right);
    DIL_EXPECT_COMPARE(s->log(), std::string("c "));   // "": the one written last
    DIL_EXPECT_COMPARE(s->toFocus(), false);           // true
    go(s, 3);
    press(s, Key_Right);
    DIL_EXPECT_COMPARE(s->log(), std::string(""));     // "d "
    DIL_EXPECT_COMPARE(s->toFocus(), true);            // false
}

DIL_TEST(KeyNav1111, a_link_implies_the_way_back)
{
    using P = ui::KeyNav1111Back;
    Screen<P> s(opts());
    s.frames(4);

    go(s, 0);
    press(s, Key_Left);
    DIL_EXPECT_COMPARE(s->aFocus(), true);     // false: nothing took Left on b
    go(s, 0);
    press(s, Key_Backtab);
    DIL_EXPECT_COMPARE(s->aFocus(), true);     // false
    go(s, 0);
    press(s, Key_Up);
    DIL_EXPECT_COMPARE(s->aFocus(), true);     // false

    // What the other end writes itself stays.
    go(s, 1);
    press(s, Key_Left);
    DIL_EXPECT_COMPARE(s->eFocus(), true);
    DIL_EXPECT_COMPARE(s->cFocus(), false);

    // Two naming one: the one inside the other; side by side, the first.
    go(s, 2);
    press(s, Key_Left);
    DIL_EXPECT_COMPARE(s->innerFocus(), true);
    go(s, 3);
    press(s, Key_Left);
    DIL_EXPECT_COMPARE(s->firstFocus(), true);
}

DIL_TEST(KeyNav1111, forwards_hear_a_key_before_the_handlers)
{
    using P = ui::KeyNav1111Forward;
    Screen<P> s(opts());
    s.frames(4);

    go(s, 0);
    s.key(Key_Space, 0, " ");
    s.frames(2);
    // Press only: the handlers here are onPressed.
    DIL_EXPECT_COMPARE(s->log(), std::string("heard host "));   // "host ": the forward never heard it

    // A Tab forwarded to a stop moves on from that stop.
    go(s, 1);
    press(s, Key_Tab);
    DIL_EXPECT_COMPARE(s->stopBFocus(), true);                  // false: stopA, the first of the chain
}

DIL_TEST(KeyNav1111, a_text_field_control_too)
{
    using P = ui::KeyNav1111Control;
    Screen<P> s(opts());
    s.frames(4);
    const auto at = [&](int pos) {
        s.call_with([&](P& p, const dil::Ctx& c) { p.fn_at(c, pos); });
        s.frames(3);
    };

    at(1);
    press(s, Key_Left);
    DIL_EXPECT_COMPARE(s->log(), std::string("left "));   // the control's Keys, once, first
    DIL_EXPECT_COMPARE(s->cursor(), 0);                   // 1: KeyNavigation.left took the key
    DIL_EXPECT_COMPARE(s->fieldFocus(), true);            // false
    press(s, Key_Left);
    DIL_EXPECT_COMPARE(s->log(), std::string("left left "));
    DIL_EXPECT_COMPARE(s->beforeFocus(), true);

    at(2);
    press(s, Key_Right);
    DIL_EXPECT_COMPARE(s->cursor(), 3);                   // 2
    press(s, Key_Right);
    DIL_EXPECT_COMPARE(s->afterFocus(), true);
}
