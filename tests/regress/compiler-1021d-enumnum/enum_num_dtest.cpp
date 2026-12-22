// 1021d fix #1 (the numbers for enum words), at run time. See enum-num.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir compiler-1021d-enumnum -Dil enum-num.dil -Cpp enum_num_dtest.cpp
#include "enum-num.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <string>

using dil::test::Screen;
using Probe = ui::EnumNum;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 300.0f;
    o.height = 200.0f;
    o.scale  = 1.0f;
    o.dt     = 1.0f / 60.0f;
    return o;
}

void dump(Screen<Probe>& s, const char* when)
{
    printf("  %-16s elide %-12s elideF %-12s fill %s\n", when, s->elideWord().c_str(),
           s->elideF().c_str(), s->fillWord().c_str());
}

} // namespace

DIL_TEST(EnumNum, numbers_map_to_words)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    dump(s, "start");
    EXPECT2(s->elideWord() == "ElideRight", "1 is ElideRight: " + s->elideWord());
    EXPECT2(s->elideF() == "ElideMiddle", "2.0 (a real) is ElideMiddle: " + s->elideF());
    EXPECT2(s->fillWord() == "PreserveAspectFit", "1 is PreserveAspectFit: " + s->fillWord());

    s->set_k(0);
    s->set_f(3.7);
    s->set_fit(6);
    EXPECT2(s.settle(), "settles after the change");
    dump(s, "changed");
    EXPECT2(s->elideWord() == "ElideLeft", "0 is ElideLeft: " + s->elideWord());
    EXPECT2(s->elideF() == "ElideNone", "3.7 is cut to 3, ElideNone: " + s->elideF());
    EXPECT2(s->fillWord() == "Pad", "6 is Pad: " + s->fillWord());

    s->set_k(42);
    s->set_fit(-1);
    EXPECT2(s.settle(), "settles after numbers with no word");
    dump(s, "no word");
    EXPECT2(s->elideWord() == "ElideNone", "42 stands for nothing: the default: " + s->elideWord());
    EXPECT2(s->fillWord() == "Stretch", "-1 stands for nothing: the default: " + s->fillWord());
}
