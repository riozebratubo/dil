// Review 2026-11-20 U1: does a new delegate copy's handler hear a value from
// before its view laid it out? Prints what the watchers heard.
//
//   .\tests\regress\dtest-run.ps1 -Dir flushnew-1120 -Dil flushnew-1120.dil -Cpp flushnew_1120_dtest.cpp
#include "flushnew-1120.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

using dil::test::Screen;

namespace {

using S = Screen<ui::FlushNew1120>;

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 400.0f;
    o.scale  = 1.0f;
    return o;
}

void report(S& s, const char* when)
{
    printf("%s: own first %.1f (%d changes), text first %.1f (%d changes), list first %.1f (%d changes)\n", when,
           (double)s->ownFirst(), (int)s->ownChanges(), (double)s->textFirst(), (int)s->textChanges(),
           (double)s->listFirst(), (int)s->listChanges());
}

} // namespace

DIL_TEST(FlushNew1120, a_new_rows_watchers_hear_no_value_from_before_its_layout)
{
    S s(opts());
    EXPECT2(s.settle(), "the screen settles");
    report(s, "first rows");
    // A value a row starts with is no change (the rule): a watcher that
    // heard one would have heard a value from before the layout, then the
    // laid-out one.
    EXPECT_COMPARE((int)s->ownChanges(), 0);
    EXPECT_COMPARE((int)s->textChanges(), 0);
    EXPECT_COMPARE((int)s->listChanges(), 0);

    s.call(&ui::FlushNew1120::fn_grow);
    EXPECT2(s.settle(), "settles again");
    report(s, "two rows more");
    EXPECT_COMPARE((int)s->ownChanges(), 0);
    EXPECT_COMPARE((int)s->textChanges(), 0);
    EXPECT_COMPARE((int)s->listChanges(), 0);

    // The watchers do hear a real change: the view made narrower.
    s.call(&ui::FlushNew1120::fn_narrow);
    EXPECT2(s.settle(), "settles narrower");
    report(s, "narrower");
    EXPECT_COMPARE((int)s->ownChanges(), 5);
    EXPECT_COMPARE((int)s->listChanges(), 5);
}
