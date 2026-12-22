// 1021c fixes #1 (aliases of enum / Image source properties) and #6 (states
// changing enums), at run time. See enum-state.dil.
//
//   .\tests\regress\dtest-run.ps1 -Dir compiler-1021c-enumstate -Dil enum-state.dil -Cpp enum_state_dtest.cpp
#include "enum-state.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <string>

using dil::test::Screen;
using Probe = ui::EnumState;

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
    printf("  %-22s elide %-12s seen %-12s middle %d  fill %s\n", when, s->elide().c_str(),
           s->seen().c_str(), (int)s->isMiddle(), s->fill().c_str());
}

} // namespace

DIL_TEST(EnumState, state_sets_and_restores)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    dump(s, "start");
    EXPECT2(s->elide() == "ElideRight", "alias reads the written word: " + s->elide());
    EXPECT2(s->seen() == "ElideRight", "a binding reads it too: " + s->seen());
    EXPECT2(s->fill() == "Stretch", "fill through the alias: " + s->fill());
    EXPECT2(!s->isMiddle(), "not ElideMiddle yet");

    s->set_narrow(true);
    EXPECT2(s.settle(), "settles in the state");
    dump(s, "narrow");
    EXPECT2(s->elide() == "ElideMiddle", "the state's computed word: " + s->elide());
    EXPECT2(s->seen() == "ElideMiddle", "the binding follows the state: " + s->seen());
    EXPECT2(s->isMiddle(), "compared with Text.ElideMiddle");
    EXPECT2(s->fill() == "Pad", "the state's literal word: " + s->fill());

    s->set_mode("ElideLeft");
    EXPECT2(s.settle(), "settles after mode");
    dump(s, "narrow, mode left");
    EXPECT2(s->elide() == "ElideLeft", "the state's value follows its binding: " + s->elide());

    s->set_narrow(false);
    EXPECT2(s.settle(), "settles out of the state");
    dump(s, "back");
    EXPECT2(s->elide() == "ElideRight", "back to the written word: " + s->elide());
    EXPECT2(s->fill() == "Stretch", "fill back: " + s->fill());
}

DIL_TEST(EnumState, alias_write_is_what_it_goes_back_to)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    s->set_elide("ElideNone");
    EXPECT2(s.settle(), "settles after the alias write");
    dump(s, "alias = ElideNone");
    EXPECT2(s->elide() == "ElideNone", "written through the alias: " + s->elide());

    s->set_narrow(true);
    EXPECT2(s.settle(), "settles in the state");
    dump(s, "narrow");
    EXPECT2(s->elide() == "ElideMiddle", "the state wins: " + s->elide());

    s->set_narrow(false);
    EXPECT2(s.settle(), "settles out");
    dump(s, "back");
    EXPECT2(s->elide() == "ElideNone", "back to what the alias wrote: " + s->elide());

    s->set_fill("PreserveAspectCrop");
    EXPECT2(s.settle(), "settles after fill");
    EXPECT2(s->fill() == "PreserveAspectCrop", "fill through the alias: " + s->fill());
    s->set_fill("NoSuchWord");
    EXPECT2(s.settle(), "settles after a bad word");
    EXPECT2(s->fill() == "Stretch", "an unknown word is the default, as a binding's: " + s->fill());
}

DIL_TEST(EnumState, image_source_alias)
{
    Screen<Probe> s(opts());
    EXPECT2(s.settle(), "settles");
    EXPECT2(s->src().empty(), "no source yet: " + s->src());
    s->set_src("nothing-here.png");
    EXPECT2(s.settle(), "settles after source");
    EXPECT2(s->src() == "nothing-here.png", "the source reads back: " + s->src());
}
