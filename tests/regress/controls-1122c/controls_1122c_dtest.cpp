// Controls review 29 (2026-11-22) #4: ApplicationWindow.title -> the main
// window's state (dil::main_window().title), which dil_app_win32 / _linux /
// _macos apply as the caption ("" there is the manifest's name).
//
//   .\tests\regress\dtest-run.ps1 -Dir controls-1122c -Dil controls-1122c-probe.dil -Cpp controls_1122c_dtest.cpp [-Style x]
#include "controls-1122c-probe.dil.h"

#include "dil/runtime/dil_window.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;
using P = ui::Controls1122cProbe;

DIL_TEST(Review1122c, application_window_title_is_the_main_windows)
{
    Screen<P> s;
    s.frames(2);
    COMPARE(dil::main_window().title, std::string("First"));   // written at Component.onCompleted
    s->fn_setTitle(dil::Ctx{}, "Notes - todo.txt");
    s.frames(2);
    COMPARE(dil::main_window().title, std::string("Notes - todo.txt"));
    s->fn_setTitle(dil::Ctx{}, "");
    s.frames(2);
    COMPARE(dil::main_window().title, std::string());
}
