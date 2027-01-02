// Prints a BottomSheet's height frame by frame, the first time it opens and the second.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil sheet-probe.dil -Cpp sheet_probe_dtest.cpp
#include "sheet-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>

using S = dil::test::Screen<ui::SheetProbe>;

DIL_TEST(Sheet, first_and_second_open)
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 800.0f;
    o.scale  = 1.0f;
    S s(o);
    s.set_size(400.0f, 800.0f);
    s.frames(5);
    printf("PROBE before any open: the sheet's own height=%.0f\n", (double)s->ownH());
    for (int round = 0; round < 2; ++round)
    {
        s->set_cmd(1);
        printf("PROBE open() %s:", round ? "again" : "the first time");
        for (int i = 0; i < 18; ++i)
        {
            s.frame();
            printf(" %.0f", (double)s->sheetH());
        }
        printf("\n");
        s->set_cmd(2);
        s.frames(30);
    }
}
