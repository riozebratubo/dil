"""v9 stage 6 diagnostics: with `adb shell setprop debug.dil.frames 1`, the app
logs once a second under "dilframe" how long its frames took on the CPU --
DIL's build, the GPU submission, and eglSwapBuffers -- the slowest of each, and
how many frames took longer than 12 ms before the swap. Silent otherwise; the
property is read once a second."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

m = Patch('src/main.cpp')
m.rep(r'''#include <dirent.h>
#include <jni.h>
#include <math.h>
#include <stdio.h>
#include <string.h>''', r'''#include <sys/system_properties.h>

#include <dirent.h>
#include <jni.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>''')
m.rep(r'''void BuildDilScreen()
{''', r'''// v9 stage 6: frame timings for the device checks, when asked for with
// `adb shell setprop debug.dil.frames 1`. Logged once a second under "dilframe".
double NowMs()
{
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

struct FrameLog
{
    bool   on        = false;
    double window    = 0.0;   // when this second began
    double checked   = 0.0;   // when the property was last read
    int    frames    = 0;
    int    slow      = 0;     // over 12 ms before the swap
    double build_sum = 0.0, build_max = 0.0;
    double gpu_max   = 0.0, swap_max = 0.0, all_max = 0.0;
    double build_ms  = 0.0;   // this frame's, set by BuildDilScreen

    void add(double build, double gpu, double swap)
    {
        ++frames;
        build_sum += build;
        build_max = build > build_max ? build : build_max;
        gpu_max   = gpu > gpu_max ? gpu : gpu_max;
        swap_max  = swap > swap_max ? swap : swap_max;
        const double all = build + gpu;
        all_max = all > all_max ? all : all_max;
        if (all > 12.0)
            ++slow;
    }

    void tick(double now)
    {
        if (now - checked > 1000.0)
        {
            checked = now;
            char v[PROP_VALUE_MAX] = {};
            __system_property_get("debug.dil.frames", v);
            on = v[0] == '1';
        }
        if (now - window < 1000.0)
            return;
        if (on && frames > 0)
            __android_log_print(ANDROID_LOG_INFO, "dilframe",
                                "frames %d slow %d build avg %.2f max %.2f gpu max %.2f swap max %.2f cpu max %.2f",
                                frames, slow, build_sum / frames, build_max, gpu_max, swap_max, all_max);
        *this = FrameLog{ on, now, checked };
    }
};
FrameLog g_frame_log;

void BuildDilScreen()
{''')
m.rep(r'''    dil::Frame f = dil::begin_fullscreen(g.scale, safe);
    g_dil.build(f.ctx);
    dil::end(f);''', r'''    dil::Frame f = dil::begin_fullscreen(g.scale, safe);
    const double built0 = NowMs();
    g_dil.build(f.ctx);
    g_frame_log.build_ms = NowMs() - built0;
    dil::end(f);''')
m.rep(r'''    if (g.show_dil)
        dil::gpu::render(dil::draw_list(), fb_w, fb_h);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    eglSwapBuffers(g.display, g.surface);
}''', r'''    const double gpu0 = NowMs();
    if (g.show_dil)
        dil::gpu::render(dil::draw_list(), fb_w, fb_h);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    const double swap0 = NowMs();
    eglSwapBuffers(g.display, g.surface);
    const double swapped = NowMs();
    if (g.show_dil)
        g_frame_log.add(g_frame_log.build_ms, swap0 - gpu0, swapped - swap0);
    g_frame_log.tick(swapped);
}''')
m.save()
print('ok')
