// Builds one part of exit-crash-probe.dil (DIL_EXIT_PART: a letter A to I),
// runs a few frames and lets the program end: the crash looked for is the one
// that comes after the tests, as the program exits.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil exit-crash-probe.dil -Cpp exit_crash_probe_dtest.cpp
#include "exit-crash-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>

using dil::test::Screen;

namespace {
template <class T>
void run()
{
    dil::test::ScreenOptions o;
    o.width  = 412.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    Screen<T> s(o);
    s.frames(20);
}
} // namespace

DIL_TEST(ExitCrash, part)
{
    const char* e = getenv("DIL_EXIT_PART");
    const char  p = e && *e ? *e : ' ';
    if (p == 'A') run<ui::ExitA>();
    if (p == 'B') run<ui::ExitB>();
    if (p == 'C') run<ui::ExitC>();
    if (p == 'D') run<ui::ExitD>();
    if (p == 'E') run<ui::ExitE>();
    if (p == 'F') run<ui::ExitF>();
    if (p == 'G') run<ui::ExitG>();
    if (p == 'H') run<ui::ExitH>();
    if (p == 'I') run<ui::ExitI>();
    if (p == 'J') run<ui::ExitJ>();
    if (p == 'K') run<ui::ExitK>();
    if (p == 'L') run<ui::ExitL>();
    if (p == 'M') run<ui::ExitM>();
    if (p == 'N') run<ui::ExitN>();
    if (p == 'O') run<ui::ExitO>();
    if (p == 'P') run<ui::ExitP>();
    if (p == 'Q') run<ui::ExitQ>();
    if (p == 'R') run<ui::ExitR>();
    printf("PROBE part %c built and dropped\n", p);
}
