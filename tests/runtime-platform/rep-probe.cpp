// Times the frame that builds N copies of a repeated block, over a range and
// over a model<T> refreshed every frame the way the preview panel's slot list
// is: linear growth means a flat per-copy cost.
//
//   tests\runtime-platform\controls-test.ps1 -Name rep-probe
#include "rep-probe.dil.h"

#include <chrono>
#include <stdio.h>
#include <string>
#include <vector>

namespace {

double g_now  = 0.0;
int    g_rows = 0;

double frame_ms(ui::RepProbe& s)
{
    g_now += 0.016;
    dil::set_frame_time(0.016f, g_now);
    const auto t0 = std::chrono::steady_clock::now();
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 800.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

namespace probe {

// A fresh vector assigned every call, as the preview's slot_rows() does.
dil::Model<ui::ProbeRow>* rows()
{
    static dil::VecModel<ui::ProbeRow> m;
    std::vector<ui::ProbeRow> v;
    for (int i = 0; i < g_rows; ++i)
    {
        ui::ProbeRow r;
        r.name  = "slot " + std::to_string(i);
        r.level = i % 3;
        r.dirty = false;
        v.push_back(r);
    }
    m.assign(std::move(v));
    return &m;
}

} // namespace probe

int main(int argc, char** argv)
{
    // With a real face, as the preview has: text is then laid out and measured.
    if (argc > 1)
        dil::font::set_default(dil::font::load_file(argv[1]), 13.0f);
    for (int n : { 125, 250, 500, 1000 })
    {
        {
            g_rows = 0;
            ui::RepProbe s;
            frame_ms(s);
            s.set_count(n);
            const double first = frame_ms(s);
            const double next  = frame_ms(s);
            printf("range %5d rows: first frame %9.1f ms (%.3f ms/row), next %7.1f ms\n", n, first,
                   first / n, next);
        }
        {
            g_rows = 0;
            ui::RepProbe s;
            frame_ms(s);
            s.set_before(3);
            frame_ms(s);
            g_rows = n;
            const double first = frame_ms(s);
            const double next  = frame_ms(s);
            printf("model+siblings %5d rows: first frame %9.1f ms (%.3f ms/row), next %7.1f ms\n", n, first,
                   first / n, next);
        }
    }
    return 0;
}
