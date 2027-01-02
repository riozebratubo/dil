// Times, for each control of cost-probe.dil: building thirty of it (ms each),
// one frame with the thirty at rest (microseconds, the best of several runs of
// 200 frames), and taking them away. Numbers are this machine's; read them
// against the Rectangle and Text rows and across styles. It asserts nothing.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil cost-probe.dil -Cpp cost_probe_dtest.cpp [-Style neu]
#include "cost-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <chrono>
#include <stdio.h>
#include <stdlib.h>

using dil::test::Screen;

namespace {
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}
double ms_since(std::chrono::steady_clock::time_point t)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}
template <class T> void run(const char* kind)
{
    const int N = 30;
    double    build = 1e9, frame = 1e9, drop = 1e9;
    for (int round = 0; round < 3; ++round)
    {
        Screen<T> s(opts());
        s.frames(5);
        auto t = std::chrono::steady_clock::now();
        s->set_n(N);
        s.frames(2);
        const double b = ms_since(t) / N;
        s.advance(1500);
        s.frames(10);
        for (int k = 0; k < 3; ++k)
        {
            t = std::chrono::steady_clock::now();
            s.frames(200);
            const double f = ms_since(t) * 1000.0 / 200.0;
            if (f < frame)
                frame = f;
        }
        t = std::chrono::steady_clock::now();
        s->set_n(0);
        s.frames(2);
        const double d = ms_since(t) / N;
        if (b < build)
            build = b;
        if (d < drop)
            drop = d;
    }
    printf("PROBE %-14s build %7.3f ms each   frame with 30 at rest %7.1f us   take away %7.3f ms each\n", kind, build,
           frame, drop);
}
} // namespace

DIL_TEST(Cost, Rect) { run<ui::CostRect>("Rect"); }
DIL_TEST(Cost, Text) { run<ui::CostText>("Text"); }
DIL_TEST(Cost, Label) { run<ui::CostLabel>("Label"); }
DIL_TEST(Cost, Button) { run<ui::CostButton>("Button"); }
DIL_TEST(Cost, ToolButton) { run<ui::CostToolButton>("ToolButton"); }
DIL_TEST(Cost, RoundButton) { run<ui::CostRoundButton>("RoundButton"); }
DIL_TEST(Cost, DelayButton) { run<ui::CostDelayButton>("DelayButton"); }
DIL_TEST(Cost, CheckBox) { run<ui::CostCheckBox>("CheckBox"); }
DIL_TEST(Cost, RadioButton) { run<ui::CostRadioButton>("RadioButton"); }
DIL_TEST(Cost, Switch) { run<ui::CostSwitch>("Switch"); }
DIL_TEST(Cost, Slider) { run<ui::CostSlider>("Slider"); }
DIL_TEST(Cost, RangeSlider) { run<ui::CostRangeSlider>("RangeSlider"); }
DIL_TEST(Cost, Dial) { run<ui::CostDial>("Dial"); }
DIL_TEST(Cost, SpinBox) { run<ui::CostSpinBox>("SpinBox"); }
DIL_TEST(Cost, ComboBox) { run<ui::CostComboBox>("ComboBox"); }
DIL_TEST(Cost, TextField) { run<ui::CostTextField>("TextField"); }
DIL_TEST(Cost, TextArea) { run<ui::CostTextArea>("TextArea"); }
DIL_TEST(Cost, ProgressBar) { run<ui::CostProgressBar>("ProgressBar"); }
DIL_TEST(Cost, BusyIndicator) { run<ui::CostBusyIndicator>("BusyIndicator"); }
DIL_TEST(Cost, ItemDelegate) { run<ui::CostItemDelegate>("ItemDelegate"); }
DIL_TEST(Cost, CheckDelegate) { run<ui::CostCheckDelegate>("CheckDelegate"); }
DIL_TEST(Cost, SwipeDelegate) { run<ui::CostSwipeDelegate>("SwipeDelegate"); }
DIL_TEST(Cost, Tumbler) { run<ui::CostTumbler>("Tumbler"); }
DIL_TEST(Cost, Segmented) { run<ui::CostSegmented>("Segmented"); }
DIL_TEST(Cost, PageIndicator) { run<ui::CostPageIndicator>("PageIndicator"); }
DIL_TEST(Cost, TabBar) { run<ui::CostTabBar>("TabBar"); }
DIL_TEST(Cost, NavigationBar) { run<ui::CostNavigationBar>("NavigationBar"); }
DIL_TEST(Cost, GroupBox) { run<ui::CostGroupBox>("GroupBox"); }
DIL_TEST(Cost, Frame) { run<ui::CostFrame>("Frame"); }
DIL_TEST(Cost, Pane) { run<ui::CostPane>("Pane"); }
DIL_TEST(Cost, ToolBar) { run<ui::CostToolBar>("ToolBar"); }
DIL_TEST(Cost, DatePicker) { run<ui::CostDatePicker>("DatePicker"); }
DIL_TEST(Cost, TimePicker) { run<ui::CostTimePicker>("TimePicker"); }
DIL_TEST(Cost, TimeSpinner) { run<ui::CostTimeSpinner>("TimeSpinner"); }
DIL_TEST(Cost, ColorPicker) { run<ui::CostColorPicker>("ColorPicker"); }
DIL_TEST(Cost, Dialog) { run<ui::CostDialog>("Dialog"); }
DIL_TEST(Cost, Menu) { run<ui::CostMenu>("Menu"); }
DIL_TEST(Cost, DateDialog) { run<ui::CostDateDialog>("DateDialog"); }
DIL_TEST(Cost, ToolTipOn) { run<ui::CostToolTipOn>("ToolTipOn"); }
