// The 2026-10-01 dilc review's findings, as a suite: review1001.dil compiled
// by dilc and run, each value checked against what the .dil says. Every check
// here failed -- quietly, with a build that passed -- before the fixes of that
// day (tests/regress/cases-1001/README.md).
//
//   .\tests\regress\review1001-dtest.ps1
#include "review1001.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cmath>

using dil::test::Screen;

namespace {

bool near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

} // namespace

// Emitter locals that hid a property's storage (x_ for a property x).
DIL_TEST(Review1001, emitter_locals_do_not_hide_properties)
{
    Screen<ui::Review1001> s;
    s.frames(2);
    COMPARE(s->interp(), std::string("s=abc i=2"));     // std::string s_ in the interpolation
    COMPARE(s->plus(), std::string("n=5"));             // ...and in "n=" + (...)
    COMPARE(s->joined(), std::string("1abc2abc3"));     // the separator read after s_ was declared
    VERIFY(s->has());                                   // xs[i_] == i_ in includes()
    COMPARE(s->looped(), 15);                           // e1_ was the loop's end, 3
    COMPARE(s->globalN(), 4);                           // n_ == n_, never stored
    COMPARE(s->globalWas(), 5);
}

// xs.includes(index) and xs.indexOf(row) in a repeated block: the copy's index
// is i_, which the helper's own counter was called too.
DIL_TEST(Review1001, a_list_asked_about_a_copys_index_and_row)
{
    Screen<ui::Review1001> s;
    s.frames(2);
    VERIFY2(s.find("text:'0:false:-1'").valid(), "row 0 is not picked");
    VERIFY2(s.find("text:'1:true:0'").valid(), "row 1 is picked, first");
    VERIFY2(s.find("text:'2:false:-1'").valid(), "row 2 is not picked");
    VERIFY2(s.find("text:'3:true:1'").valid(), "row 3 is picked, second");
    VERIFY2(s.find("text:'a@0'").valid(), "a is at 0");
    VERIFY2(s.find("text:'b@1'").valid(), "b is at 1");
    VERIFY2(s.find("text:'c@2'").valid(), "c is at 2");
}

// An int and a real make a real, whichever is first.
DIL_TEST(Review1001, inferred_types_take_every_value_into_account)
{
    Screen<ui::Review1001> s;
    s.frames(2);
    VERIFY2(near(s->half(), 1.5f), "return 0 then return x * 0.5 returns a real");
    VERIFY2(near(s->mixed(), 2.5f), "[1, 2.5, 3.75] is a list of reals");
    VERIFY2(near(s->cut(), 1.5f), "a local declared real keeps the fraction");
}

DIL_TEST(Review1001, strings_and_maps)
{
    Screen<ui::Review1001> s;
    s.frames(2);
    COMPARE(s->nulLength(), 3);
    VERIFY(s->literalEq());
    VERIFY(s->literalLt());
    COMPARE(s->apples(), 0);
    s.call(&ui::Review1001::fn_eat);
    COMPARE(s->apples(), 4);
}

// A switch case that ends in `continue`.
DIL_TEST(Review1001, switch_case_ending_in_continue)
{
    Screen<ui::Review1001> s;
    s.frames(2);
    COMPARE(s->switched(), 115);   // eight ones, a hundred, and the 7 passed in
}

// `page <=> me.mine` on the root of a component based on the one that
// declares page: both follow each other, whoever is written.
DIL_TEST(Review1001, two_way_on_a_derived_root)
{
    Screen<ui::Review1001> s;
    s.frames(2);
    COMPARE(s->linkedPage(), 3);        // page starts as mine is
    COMPARE(s->linkedMine(), 3);

    s.call(&ui::Review1001::fn_bumpBase);   // the base's own handler writes page
    COMPARE(s->linkedMine(), 4);
    COMPARE(s->linkedPage(), 4);

    s.call(&ui::Review1001::fn_setPage9);    // page given from outside
    COMPARE(s->linkedMine(), 9);
    COMPARE(s->linkedPage(), 9);

    s.call(&ui::Review1001::fn_setMine12);   // and the other side written
    COMPARE(s->linkedPage(), 12);
    COMPARE(s->linkedMine(), 12);

    s.call(&ui::Review1001::fn_bumpBase);    // the link is still there after all of it
    COMPARE(s->linkedPage(), 13);
    COMPARE(s->linkedMine(), 13);
}
