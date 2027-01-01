// Prints the widths width-probe.dil's controls end up with.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil width-probe.dil -Cpp width_probe_dtest.cpp -Style simple
#include "width-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "dil/render/dil_font.h"
#include <string>

#include <stdio.h>
#include <stdlib.h>

using dil::test::Screen;

DIL_TEST(Width, as_written)
{
    // The pictures' font (tools/controls-audit/probes/x.cpp -> the root).
    std::string dir = __FILE__;
    for (int up = 0; up < 4; ++up)
        dir = dir.substr(0, dir.find_last_of("/\\"));
    if (dil::font::Face* f = dil::font::load_file((dir + "/dil/fonts/roboto-flex/RobotoFlex-Regular.ttf").c_str()))
        dil::font::set_default(f, 16.0f);
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    Screen<ui::WidthProbe> s(o);
    s.frames(5);
    printf("PROBE ComboBox width 160, long item: free=%g in a 180 column=%g; width fill in the column=%g editable=%g\n",
           (double)s->comboFree(), (double)s->comboInColumn(), (double)s->comboFill(), (double)s->comboEditable());
    printf("PROBE in the 180 column, width fill: TextField=%g Button=%g SegmentedButton=%g TabBar=%g MenuBar=%g GroupBox=%g PageIndicator(30)=%g\n",
           (double)s->fieldInColumn(), (double)s->buttonInColumn(), (double)s->segInColumn(), (double)s->tabsInColumn(),
           (double)s->menuBarInColumn(), (double)s->groupInColumn(), (double)s->pagesInColumn());
    printf("PROBE a 180 column in a row: column=%g ComboBox fill=%g TextField fill=%g\n", (double)s->nestedColumn(),
           (double)s->nestedCombo(), (double)s->nestedField());
    printf("PROBE width 100 written in a 300 column: Button=%g Rectangle=%g ComboBox=%g\n", (double)s->writtenButton(),
           (double)s->writtenRect(), (double)s->writtenCombo());
    printf("PROBE ComboBox in a row as wide as its content: short=%g long=%g\n", (double)s->comboInContentRow(),
           (double)s->comboLongInContentRow());
    if (const char* shot = getenv("DIL_PROBE_SHOT"))
        s.grab().matches(shot);
    printf("PROBE SpinBox width 40: free=%g in a row=%g; Slider width 12=%g; Switch width 20=%g\n",
           (double)s->spinFree(), (double)s->spinInRow(), (double)s->sliderInRow(), (double)s->switchInRow());
}
