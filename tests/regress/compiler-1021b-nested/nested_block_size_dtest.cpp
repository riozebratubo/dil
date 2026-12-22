// 1021b review: implicit size over a block nested directly in a block. See
// nested-block-size.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir compiler-1021b-nested -Dil nested-block-size.dil -Cpp nested_block_size_dtest.cpp
#include "nested-block-size.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <string>

using dil::test::Screen;
using Probe = ui::NestedBlockSize;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 600.0f;
    o.scale  = 1.0f;
    o.dt     = 1.0f / 60.0f;
    return o;
}

std::string num(double v) { return std::to_string(v); }

void dump(Screen<Probe>& s, const char* when)
{
    printf("  %-14s box h %g  after y %g  box2 h %g  after2 y %g\n", when,
           s.find("#box").rect().h, s.find("#after").rect().y,
           s.find("#box2").rect().h, s.find("#after2").rect().y);
}

} // namespace

DIL_TEST(NestedBlockSize, inner_if_resizes)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    dump(s, "a b");
    EXPECT2(s.find("#box").rect().h > 109.5f, "box holds both rects at first: " + num(s.find("#box").rect().h));
    s->set_b(false);
    EXPECT2(s.settle(), "settles after b=false");
    dump(s, "a !b");
    EXPECT2(s.find("#box").rect().h < 10.5f,
            "inner if off: box is 10 tall, got " + num(s.find("#box").rect().h));
    EXPECT2(s.find("#after").rect().y < 10.5f,
            "inner if off: after at y 10, got " + num(s.find("#after").rect().y));
    s->set_b(true);
    EXPECT2(s.settle(), "settles after b=true");
    dump(s, "a b again");
    EXPECT2(s.find("#box").rect().h > 109.5f, "inner if on again: 110, got " + num(s.find("#box").rect().h));
}

DIL_TEST(NestedBlockSize, for_in_if_resizes)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    dump(s, "n=2");
    EXPECT2(s.find("#box2").rect().h > 39.5f && s.find("#box2").rect().h < 40.5f,
            "two rows: 40, got " + num(s.find("#box2").rect().h));
    s->set_n(5);
    EXPECT2(s.settle(), "settles after n=5");
    dump(s, "n=5");
    EXPECT2(s.find("#box2").rect().h > 99.5f,
            "five rows: 100, got " + num(s.find("#box2").rect().h));
}

DIL_TEST(NestedBlockSize, for_as_root_implicit_resizes)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    s->set_n(5);
    EXPECT2(s.settle(), "settles after n=5");
    dump(s, "root n=5");
    EXPECT2(s.find("#lst").rect().h > 99.5f,
            "component root, five rows: 100, got " + num(s.find("#lst").rect().h));
}

DIL_TEST(NestedBlockSize, flickable_content_height_grows)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    printf("  n=2  marker h %g\n", s.find("#marker").rect().h);
    EXPECT2(s.find("#marker").rect().h > 39.5f, "two rows: marker 40, got " + num(s.find("#marker").rect().h));
    s->set_n(5);
    EXPECT2(s.settle(), "settles after n=5");
    printf("  n=5  marker h %g\n", s.find("#marker").rect().h);
    EXPECT2(s.find("#marker").rect().h > 99.5f,
            "five rows: a binding reading col3.height gives 100, got " + num(s.find("#marker").rect().h));
}
