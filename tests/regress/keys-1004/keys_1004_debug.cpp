// Debug probe (2026-11-17) for Keys1004::forward_to_in_order_until_accepted:
// who holds the keys after settle, and where 'A' goes.
//
//   .\tests\regress\dtest-run.ps1 -Dir keys-1004 -Dil keys-1004.dil -Cpp keys_1004_debug.cpp
#include "keys-1004.dil.h"

#include "dil/runtime/dil_focus.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

using dil::test::Screen;

DIL_TEST(Keys1004Debug, who_has_the_keys)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 300.0f;
    o.scale  = 1.0f;
    Screen<ui::Keys1004> s(o);
    const bool settled = s.settle();
    dil::Item* holder = s.find("#holder").item();
    dil::Item* a      = dil::focus::active(s.root());
    printf("settled %d holder %p active %p holder.wants %d has %d active_focus %d visible %d\n", (int)settled,
           (void*)holder, (void*)a, holder ? (int)holder->wants_focus : -1, holder ? (int)holder->has_focus() : -1,
           holder ? (int)holder->active_focus() : -1, holder ? (int)holder->keys_visible() : -1);
    for (dil::Item* p = holder; p; p = p->parent)
        printf("  up: %p visible %d enabled %d scope %d\n", (void*)p, (int)p->visible, (int)p->enabled,
               (int)p->focus_scope);
    s.key('A');
    printf("after A: holderN %d aN %d bN %d outerN %d\n", (int)s->holderN(), (int)s->aN(), (int)s->bN(),
           (int)s->outerN());
    for (const dil::input::KeyResult& r : dil::input::key_results(s.session()))
        printf("  result key %d press %d accepted %d\n", r.key, (int)r.press, (int)r.accepted);
}
