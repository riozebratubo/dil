// A measuring aid for the preview only (CMakeLists.txt: PREVIEW_HARNESS): the
// wall-clock time from one frame's tasks to the next, which is what a frame
// cost whenever it took longer than the display's period. Printed when the
// preview exits, so docs/PERFORMANCE.md can quote real numbers:
//
//   frame stats: 199 frames, avg 6.0 ms, max 102.6 ms, max after startup 9.1 ms, 1 over 16.7 ms
//
// Nothing here is written into the screen, so measuring does not change what
// is measured.

#include "dil/runtime/dil.h"

#include <chrono>
#include <cstdio>

namespace
{
using Clock = std::chrono::steady_clock;

struct Stats
{
    Clock::time_point last{};
    bool              started = false;
    int               frames  = 0;
    int               slow    = 0;
    double            sum     = 0.0;
    double            max     = 0.0;
    double            later   = 0.0;   // the worst after the first 10 frames: not startup

    ~Stats()
    {
        if (frames > 0)
            printf("frame stats: %d frames, avg %.1f ms, max %.1f ms, max after startup %.1f ms, %d over 16.7 ms\n",
                   frames, sum / frames, max, later, slow);
    }
};

Stats g_stats;

void on_frame()
{
    const Clock::time_point now = Clock::now();
    if (g_stats.started)
    {
        const double ms = std::chrono::duration<double, std::milli>(now - g_stats.last).count();
        ++g_stats.frames;
        g_stats.sum += ms;
        g_stats.max = ms > g_stats.max ? ms : g_stats.max;
        if (g_stats.frames > 10 && ms > g_stats.later)
            g_stats.later = ms;
        if (ms > 16.7)
            ++g_stats.slow;
    }
    g_stats.started = true;
    g_stats.last    = now;
}

struct Install
{
    Install() { dil::add_frame_task_hook(&on_frame); }
};
Install g_install;
}
