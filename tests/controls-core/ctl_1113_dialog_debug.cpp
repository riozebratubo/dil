// Debug probe (2026-11-17) for Ctl1113::a_dialog_keeps_the_keyboard_while_it_is_up:
// where focus is after the dialog opens, and after each Tab.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\controls-core -Dil ctl-1112-probe.dil -Cpp ctl_1113_dialog_debug.cpp
#include "ctl-1112-probe.dil.h"

#include "dil/runtime/dil_focus.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

using dil::test::Screen;

namespace {

void where(Screen<ui::Ctl1113Keys>& s, const char* when)
{
    dil::Item* held = dil::overlay::key_root();
    dil::Item* in_held = held ? dil::focus::active(*held) : nullptr;
    dil::Item* in_page = dil::focus::active(s.root());
    printf("%-16s dialogUp %d firstHas %d underHas %d | key_root %p active-in-it %p | active-in-page %p\n", when,
           (int)s->dialogUp(), (int)s->firstHas(), (int)s->underHas(), (void*)held, (void*)in_held, (void*)in_page);
}

} // namespace

DIL_TEST(Ctl1113Debug, dialog_tab_trace)
{
    using namespace dil::keys;
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 500.0f;
    o.scale  = 1.0f;
    Screen<ui::Ctl1113Keys> s(o);
    s.key(Key_Tab);
    s.frames(3);
    where(s, "first tab");
    s.call_with([&](ui::Ctl1113Keys& p, const dil::Ctx& c) { p.fn_openDialog(c); });
    s.frames(4);
    where(s, "opened");
    s.frames(30);
    where(s, "opened +30");
    for (int i = 0; i < 3; ++i)
    {
        s.key(Key_Tab);
        s.frames(3);
        char buf[32];
        snprintf(buf, sizeof buf, "tab %d", i + 1);
        where(s, buf);
        for (const dil::input::KeyResult& r : dil::input::key_results(s.session()))
            printf("    result key %x press %d accepted %d\n", r.key, (int)r.press, (int)r.accepted);
        s.type("z");
        s.frames(3);
        snprintf(buf, sizeof buf, "typed z %d", i + 1);
        where(s, buf);
        printf("    typed so far '%s' log '%s'\n", std::string(s->typed()).c_str(), std::string(s->log()).c_str());
    }
}
