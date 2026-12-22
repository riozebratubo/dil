// dil::Application -- the Android host, as DIL's rather than each app's.
//
//   NativeActivity (no Java source, no classes.dex)  ->  EGL + GLES 3  ->  DIL
//
// This was src/main.cpp until v13: one host that knew which app it was through
// a compile definition. It is the same code, with the app taken out of it. What
// changed is where the app's own parts come from -- the screen from run()'s
// template argument, per-frame C++ from run()'s callback -- and nothing about
// how a frame is decided on, built, or shown.
//
// Entry point is android_main(), supplied here for every app: it brings the platform up, makes the Application and calls the
// app's dil_main(). The NDK's android_native_app_glue calls it on the thread it
// made for the activity.

#include "dil/runtime/dil_i18n.h"
#include "dil/debug/dil_inspect.h"
#include "dil/app/dil_app.h"
#include "dil/app/dil_debug_wait.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_trace.h"

#include <android_native_app_glue.h>

#include <android/input.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_activity.h>
#include <android/native_window.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <sys/system_properties.h>

#include <algorithm>
#include <atomic>
#include <mutex>

#include <dlfcn.h>
#include <sched.h>
#include <stdlib.h>
#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_pacing.h"
#include "dil/runtime/dil_settings.h"
#include "dil/support/dil_android.h"
#if DIL_INBOUND
#include "dil/platform/dil_inbound.h"
#endif

// The controls' Theme: the colour behind the system bars, and what
// debug.dil.theme switches. It is generated into the app's own namespace --
// `ui` unless dil_add_ui() was told otherwise -- so the namespace arrives as a
// compile definition, the way the preview takes DIL_PREVIEW_NS.
#ifndef DIL_UI_NS
#define DIL_UI_NS ui
#endif
#include "theme.dil.h"
namespace app_ui = DIL_UI_NS;

#define LOGE(...) dil::log_error("dilapp", __VA_ARGS__)

// The Application constructed last. Android may start a new activity's
// android_main while the previous one in the same process is still tearing
// down; the renderer, the EGLDisplay and the platform glue are the
// process's, so only the current instance may tear them down.
static std::atomic<const dil::Application*> g_current_app{ nullptr };

// DIL's runtime is the process's and was written for one thread. Two
// activity instances in one process each have a thread of their own, so
// whichever enters DIL -- to build its screen, take input, run a command or
// draw -- holds this. One instance alone never waits on it.
static std::mutex g_dil_lock;
#define LOGI(...) dil::log_info("dilapp", __VA_ARGS__)

namespace dil {

namespace {

double NowSeconds()
{
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

double NowMs() { return NowSeconds() * 1000.0; }

//-----------------------------------------------------------------------------
// Vsync (P13)
//-----------------------------------------------------------------------------
//
// AChoreographer's frame callback hands the time of each vsync, on the same
// CLOCK_MONOTONIC NowSeconds() reads. Asked for only while frames keep
// coming (a sleeping app is not woken at every vsync), and looked up at run
// time: postFrameCallback64 is API 29, postFrameCallback API 24 (whose `long`
// is only wide enough on a 64-bit build).

// Whether display `d` has the EGL extension `name`.
bool egl_has(EGLDisplay d, const char* name)
{
    const char* ext = eglQueryString(d, EGL_EXTENSIONS);
    if (!ext)
        return false;
    const size_t n = strlen(name);
    for (const char* at = strstr(ext, name); at; at = strstr(at + 1, name))
        if ((at == ext || at[-1] == ' ') && (at[n] == ' ' || at[n] == 0))
            return true;
    return false;
}

// P14: the EGL extensions partial redraw needs, looked up once per display.
#ifndef EGL_BUFFER_AGE_EXT
#define EGL_BUFFER_AGE_EXT 0x313D
#endif
struct EglDamage
{
    typedef EGLBoolean (*Rects)(EGLDisplay, EGLSurface, EGLint*, EGLint);
    bool  age      = false;     // EGL_EXT_buffer_age
    Rects set      = nullptr;   // eglSetDamageRegionKHR
    Rects swap     = nullptr;   // eglSwapBuffersWithDamageKHR / EXT

    void look(EGLDisplay d)
    {
        auto has = [&](const char* name) { return egl_has(d, name); };
        // KHR_partial_update brings the same query (EGL_BUFFER_AGE_KHR, 0x313D).
        age  = has("EGL_EXT_buffer_age") || has("EGL_KHR_partial_update");
        set  = has("EGL_KHR_partial_update") ? (Rects)eglGetProcAddress("eglSetDamageRegionKHR") : nullptr;
        swap = has("EGL_KHR_swap_buffers_with_damage") ? (Rects)eglGetProcAddress("eglSwapBuffersWithDamageKHR")
             : has("EGL_EXT_swap_buffers_with_damage") ? (Rects)eglGetProcAddress("eglSwapBuffersWithDamageEXT")
                                                         : nullptr;
    }
};

struct AChoreographer;
typedef void (*FrameCb64)(int64_t frame_ns, void* data);
typedef void (*FrameCbLong)(long frame_ns, void* data);

struct Vsync
{
    AChoreographer* (*get_instance)()                                      = nullptr;
    void (*post64)(AChoreographer*, FrameCb64, void*)                      = nullptr;
    void (*post_long)(AChoreographer*, FrameCbLong, void*)                 = nullptr;
    bool     looked  = false;
    bool     pending = false;   // a callback asked for and not yet heard
    double   last    = 0.0;     // the latest vsync heard, seconds
    uint32_t heard   = 0;       // how many have been heard

    static void heard64(int64_t ns, void* data)
    {
        Vsync* v   = (Vsync*)data;
        v->pending = false;
        v->last    = (double)ns / 1e9;
        ++v->heard;
    }
    static void heard_long(long ns, void* data) { heard64((int64_t)ns, data); }

    // Asks for the next vsync's time; nothing when the platform cannot say.
    void ask()
    {
        if (!looked)
        {
            looked = true;
            if (void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL))
            {
                get_instance = (AChoreographer * (*)()) dlsym(lib, "AChoreographer_getInstance");
                post64 = (void (*)(AChoreographer*, FrameCb64, void*))dlsym(lib, "AChoreographer_postFrameCallback64");
                if (sizeof(long) == 8)
                    post_long = (void (*)(AChoreographer*, FrameCbLong, void*))dlsym(lib,
                                                                                      "AChoreographer_postFrameCallback");
            }
        }
        if (pending || !get_instance || (!post64 && !post_long))
            return;
        AChoreographer* ch = get_instance();   // this thread's: it has a looper
        if (!ch)
            return;
        pending = true;
        if (post64)
            post64(ch, &Vsync::heard64, this);
        else
            post_long(ch, &Vsync::heard_long, this);
    }
};

// The frame thread's performance hint (ADPF, android/performance_hint.h, API
// 33): each built frame's work against the display's period, so the scheduler
// sizes the thread to it. Without one, a frame thread that is busy a fifth of
// the time is left on the small cores, and a frame painting new content there
// takes two or three periods -- the 35-40 ms frames a flung grid showed under
// Perfetto, where the same build on a big core takes one. Looked up through
// dlopen: the app still runs where there is none.
//
// Where there is no session -- before API 33, or a phone whose power HAL has no
// hint support (the test Xiaomi: "HAL Support: false"), which is where it was
// seen: 89% of the slow frames' work ran on cpu0-3 -- the thread is kept on the
// bigger cores itself, for a second after each frame whose work took a third
// of the period or more: a scroll or an animation that has work to do, not a
// blinking cursor. `setprop debug.dil.bigcores 0` turns that off, 1 does it
// even with a session (to compare).
struct PerfHint
{
    struct Manager;
    struct Session;
    Manager* (*get_manager)()                                           = nullptr;
    Session* (*create)(Manager*, const int32_t*, size_t, int64_t)       = nullptr;
    int (*update_target)(Session*, int64_t)                             = nullptr;
    int (*report)(Session*, int64_t)                                    = nullptr;
    void (*close)(Session*)                                             = nullptr;
    bool     looked  = false;
    bool     looked_session = false;
    bool     looked_big     = false;
    Session* session = nullptr;
    int64_t  target  = 0;   // ns, as the session was last told

    // The cores the thread is kept on without a session: those above the
    // smallest capacity, when they differ.
    cpu_set_t all{}, big{};
    bool      have_big  = false;
    bool      pinned    = false;
    double    until_ms  = 0.0;    // pinned until then, unless another heavy frame comes
    double    prop_ms   = -1e9;   // when debug.dil.bigcores was last read
    int       pin_mode  = -1;     // -1 by itself (no session), 0 never, 1 always
    // How heavy a frame is that keeps it (its work at least period / heavy_div),
    // and for how long after one: debug.dil.bigcores.div and .hold, to try
    // others on another phone. One third and a second measured best on the
    // Xiaomi; a quarter-second hold and a half period were the same within the
    // runs' noise (2026-10-31).
    double    hold_ms   = 1000.0;
    double    heavy_div = 3.0;

    void find_big()
    {
        long cap[CPU_SETSIZE];
        int  n = 0;
        for (; n < CPU_SETSIZE; ++n)
        {
            char path[96];
            snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpu_capacity", n);
            FILE* f = fopen(path, "r");
            if (!f)
            {
                snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", n);
                f = fopen(path, "r");
            }
            if (!f)
                break;
            long v = 0;
            if (fscanf(f, "%ld", &v) != 1)
                v = 0;
            fclose(f);
            cap[n] = v;
        }
        if (n < 2)
            return;
        long lo = cap[0], hi = cap[0];
        for (int i = 1; i < n; ++i)
        {
            lo = std::min(lo, cap[i]);
            hi = std::max(hi, cap[i]);
        }
        if (lo <= 0 || hi <= lo)
            return;   // all the same, or unreadable
        CPU_ZERO(&all);
        CPU_ZERO(&big);
        int nbig = 0;
        for (int i = 0; i < n; ++i)
        {
            CPU_SET(i, &all);
            if (cap[i] > lo)
            {
                CPU_SET(i, &big);
                ++nbig;
            }
        }
        have_big = nbig > 0;
        if (have_big)
            dil::log_info("dil", "frame thread: %d of %d cores kept for heavy frames (no performance hint)", nbig, n);
    }

    void pin(bool on)
    {
        if (on == pinned)
            return;
        if (sched_setaffinity(0, sizeof(cpu_set_t), on ? &big : &all) == 0)
        {
            pinned = on;
            dil::trace::counter("dil big cores", on ? 1 : 0);
        }
        else if (on)
            have_big = false;   // refused: not asked again
    }

    // One frame's work, start to swap, on the frame thread, at `now_ms`.
    void frame(double work_ms, double period_s, double now_ms)
    {
        if (now_ms - prop_ms > 1000.0)
        {
            prop_ms = now_ms;
            char v[PROP_VALUE_MAX] = {};
            __system_property_get("debug.dil.bigcores", v);
            pin_mode = v[0] == '0' ? 0 : v[0] == '1' ? 1 : -1;
            char h[PROP_VALUE_MAX] = {};
            __system_property_get("debug.dil.bigcores.hold", h);
            hold_ms = h[0] && atof(h) > 0.0 ? atof(h) : 1000.0;
            char d[PROP_VALUE_MAX] = {};
            __system_property_get("debug.dil.bigcores.div", d);
            heavy_div = d[0] && atof(d) > 0.0 ? atof(d) : 3.0;
        }
        hint(work_ms, period_s);
        const bool keep = pin_mode == 1 || (pin_mode < 0 && !session);
        if (!keep)
        {
            if (pinned)
                pin(false);
            return;
        }
        if (!have_big)
            return;
        const double period_ms = (period_s > 0.0 ? period_s : 1.0 / 60.0) * 1000.0;
        if (work_ms >= period_ms / heavy_div)
        {
            until_ms = now_ms + hold_ms;
            pin(true);
        }
        else if (pinned && now_ms > until_ms)
            pin(false);
    }

    void hint(double work_ms, double period_s)
    {
        if (!looked)
        {
            looked = true;
            if (void* lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL))
            {
                get_manager   = (Manager * (*)()) dlsym(lib, "APerformanceHint_getManager");
                create        = (Session * (*)(Manager*, const int32_t*, size_t, int64_t))
                    dlsym(lib, "APerformanceHint_createSession");
                update_target = (int (*)(Session*, int64_t))dlsym(lib, "APerformanceHint_updateTargetWorkDuration");
                report        = (int (*)(Session*, int64_t))dlsym(lib, "APerformanceHint_reportActualWorkDuration");
                close         = (void (*)(Session*))dlsym(lib, "APerformanceHint_closeSession");
            }
            if (!get_manager || !create || !update_target || !report || !close)
                get_manager = nullptr;
        }
        if (!looked_session && get_manager)
        {
            looked_session = true;
            const int64_t want = (int64_t)((period_s > 0.0 ? period_s : 1.0 / 60.0) * 1e9);
            const int32_t tid  = (int32_t)gettid();
            if (Manager* m = get_manager())
                session = create(m, &tid, 1, want);
            target = want;
        }
        if (!looked_big)
        {
            looked_big = true;
            find_big();
        }
        if (!session)
            return;
        // A display switching rate (120 Hz to 60, a saver) moves the target with it.
        const int64_t want = (int64_t)(period_s * 1e9);
        if (want > 0 && (want > target + target / 16 || want < target - target / 16))
        {
            update_target(session, want);
            target = want;
        }
        const int64_t ns = (int64_t)(work_ms * 1e6);
        if (ns > 0)
            report(session, ns);
    }
    ~PerfHint()
    {
        if (session)
            close(session);
    }
};

} // namespace

//-----------------------------------------------------------------------------
// The loop's state
//-----------------------------------------------------------------------------
//
// One per running Application, on run_()'s stack. The glue's callbacks are C
// function pointers, so they find it through android_app::userData, which
// native_app_glue leaves to the app.

struct AppLoop
{
    Application* owner   = nullptr;
    android_app* app     = nullptr;
    EGLDisplay   display = EGL_NO_DISPLAY;
    EGLSurface   surface = EGL_NO_SURFACE;
    EGLContext   context = EGL_NO_CONTEXT;
    EGLConfig    config  = nullptr;
    bool         ready   = false;   // a surface to draw into

    // While there is no window (the app is off screen) the context is kept,
    // current on nothing (EGL_KHR_surfaceless_context) or on `parked`, a 1 x 1
    // pbuffer: see park_display().
    EGLSurface   parked      = EGL_NO_SURFACE;
    bool         surfaceless = false;

    // Render on demand. A frame is drawn when something marked the screen
    // dirty -- input, a lifecycle or configuration change, a new window, work
    // finished on another thread -- or when the last frame asked for one:
    // `next` as soon as the display can show it, or by frame time `at`
    // (dil::kNever for no time at all). Otherwise the loop sleeps in
    // ALooper_pollOnce() and nothing runs.
    bool   dirty = true;
    bool   next  = false;
    double at    = dil::kNever;
    double last  = 0.0;   // when the last frame was drawn

    // A frame that changed nothing on screen is not swapped, and the swap is
    // what held the loop to the display: an animation nobody can see (a
    // spinner on a page out of view) then rebuilt the screen back to back, a
    // whole core (an app, 2026-10-20). So a skipped frame that wants the
    // next holds it until the next vsync is heard, or a period has passed.
    double   hold_until = 0.0;
    uint32_t hold_vsync = 0;
    bool held() const { return hold_until > 0.0 && vsync.heard == hold_vsync && NowSeconds() < hold_until; }

    // Only fast animations asked for the next frame (dil.h, "Fast frames"),
    // and the size the last full frame was built for.
    bool  fast_next = false;
    EGLint fast_fb_w = 0, fast_fb_h = 0;

    // dt from vsync to vsync, or snapped to the period (dil_pacing.h, P13).
    dil::FramePacer pacer;
    Vsync           vsync;
    PerfHint        hint;   // the frame thread's work, for the scheduler

    // What changed from frame to frame, and what EGL can do with it (P14).
    dil::DamageTracker damage;
    EglDamage          egl_damage;

    double started_ms  = 0.0;   // when the Application was constructed
    bool   first_shown = false;

    // The activity's lifecycle as DIL's Application.state -- mapped on
    // Android: resumed and focused is active, visible without focus is
    // inactive, stopped is suspended (the process may be killed from there).
    bool started = false;
    bool resumed = false;
    bool focused = false;

    void push_lifecycle() const
    {
        // Application.state is the process's, and belongs to the newest
        // instance: an old one stopping after a new one started says nothing.
        if (g_current_app.load() != owner)
            return;
        const dil::app::State s = !started             ? dil::app::State::Suspended
                                : (resumed && focused) ? dil::app::State::Active
                                                       : dil::app::State::Inactive;
        dil::android::set_lifecycle(s);
    }

    dil::Component& screen() const { return *owner->screen_; }

    bool init_display();
    bool resume_display();
    void park_display();
    void term_display();
    void draw_frame();
    void frame_without_surface();
    int  sleep_ms() const;
    bool frame_due() const;
};

namespace {

AppLoop* loop_of(android_app* app) { return (AppLoop*)app->userData; }

//-----------------------------------------------------------------------------
// Frame timings and debug switches
//-----------------------------------------------------------------------------

// Frame timings for the device checks, when asked for with
// `adb shell setprop debug.dil.frames 1`. Logged once a second under
// "dilframe" -- a second in which frames were drawn, that is: an idle screen
// logs nothing, since it draws nothing.
struct FrameLog
{
    bool   on        = false;
    double window    = 0.0;   // when this second began
    double checked   = 0.0;   // when the property was last read
    int    frames    = 0;
    int    slow      = 0;     // over 12 ms before the swap
    int    partial   = 0;     // drawn only where they changed (P14)
    int    skipped   = 0;     // unchanged: neither drawn nor swapped
    int    fast      = 0;     // fast frames: last frame's list, rewritten (dil.h)
    int    built     = 0;     // screens built, drawn or not -- what costs the CPU
    double built_sum = 0.0;   // ...and their build time, ms
    int    woke = 0, due = 0, asked = 0;   // why each was built: a wake, a time come, the frame before
    int    refused = 0;                    // ...of which a fast frame was tried, and refused
    dil::PhaseSteps steps;    // the builds' steps (dil::phase_mark), while `on`
    double area      = 0.0;   // the share of the screen drawn, summed
    double build_sum = 0.0, build_max = 0.0;
    double gpu_max   = 0.0, swap_max = 0.0, all_max = 0.0;
    // debug.dil.force (tools/scene-graph-measure): every frame built, so a
    // build's cost can be split with nothing touched. 1 = as it is, 2 = and
    // drawn whole, 3 = and every layout and recording thrown away first.
    int    force     = 0;
    double paint_sum = 0.0, damage_sum = 0.0;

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
            char fv[PROP_VALUE_MAX] = {};
            __system_property_get("debug.dil.force", fv);
            force = atoi(fv);
        }
        if (now - window < 1000.0)
            return;
        if (on && (frames > 0 || fast > 0 || built > 0))
            __android_log_print(ANDROID_LOG_INFO, "dilframe",
                                "frames %d slow %d build avg %.2f max %.2f gpu max %.2f swap max %.2f cpu max %.2f"
                                " | partial %d skipped %d drawn %.0f%% of the screen | fast %d | built %d (%.1f ms)"
                                " woke %d due %d asked %d refused %d",
                                frames, slow, build_sum / (frames > 0 ? frames : 1), build_max, gpu_max, swap_max, all_max, partial,
                                skipped, frames > 0 ? 100.0 * area / frames : 0.0, fast, built, built_sum, woke,
                                due, asked, refused);
        const dil::PhaseTimes ph = dil::phase_times_take();
        const dil::PhaseSteps st = dil::phase_steps_take(steps);
        if (on && built > 0 && st.builds > 0)
        {
            char line[512];
            int  at = snprintf(line, sizeof line, "steps per build (ms):");
            for (int k = 0; k < dil::kPhaseCount && at < (int)sizeof line; ++k)
                at += snprintf(line + at, sizeof line - at, " %s %.3f", dil::phase_name(k), st.ms[k] / st.builds);
            __android_log_print(ANDROID_LOG_INFO, "dilframe", "%s", line);
            __android_log_print(ANDROID_LOG_INFO, "dilframe",
                                "phases per build: input %.3f layout %.3f paint %.3f end %.3f | damage %.3f ms"
                                " | verts %llu cmds %llu per end",
                                ph.input_ms / built, ph.layout_ms / built, paint_sum / built, ph.end_ms / built,
                                damage_sum / built, ph.ends ? ph.verts / ph.ends : 0ull,
                                ph.ends ? ph.cmds / ph.ends : 0ull);
        }
        const int keep_force = force;
        *this = FrameLog{ on, now, checked };
        force = keep_force;
    }
};
FrameLog g_frame_log;

int CountItems(const dil::Item& it)
{
    int n = 1;
    if (const std::vector<dil::Item*>* kids = it.child_list())
        for (const dil::Item* k : *kids)
            n += CountItems(*k);
    return n;
}

// The memory audit: what DIL itself holds on the CPU side, besides what
// `dumpsys meminfo` sees from outside (GPU memory, the whole heap).
void LogMemory(const AppLoop& loop)
{
    const dil::DrawList&          dl = dil::draw_list();
    const dil::font::AtlasStats   a  = dil::font::atlas_stats();
    const dil::PaintCacheCounters pc = dil::paint_cache_counters();
    const size_t draw_bytes = dl.vertices().capacity() * sizeof(dil::DrawVert) +
                              dl.indices().capacity() * sizeof(dil::DrawIdx) +
                              dl.commands().capacity() * sizeof(dil::DrawCmd);
    const size_t atlas_bytes = (size_t)a.pages * (size_t)a.page_w * (size_t)a.page_h;
    const struct mallinfo mi = mallinfo();
    __android_log_print(ANDROID_LOG_INFO, "dilmem",
                        "items %d | draw list %zu B (%zu vtx, %zu idx, %zu cmds) | "
                        "atlas %d pages %dx%d = %zu B, %d glyphs, %d faces | "
                        "recordings %zu B | malloc in use %zu B",
                        CountItems(loop.screen().root()), draw_bytes, dl.vertices().capacity(),
                        dl.indices().capacity(), dl.commands().capacity(), a.pages, a.page_w,
                        a.page_h, atlas_bytes, a.glyphs, a.faces, pc.bytes,
                        (size_t)mi.uordblks);
}

// Debug switches the device checks set with `adb shell setprop`, read on every
// frame drawn -- a system property is a shared-memory read -- and acted on when
// one changes. An idle app draws nothing, so a check sets the property and then
// wakes the app with any input (tests/runtime-platform uses a Shift key press).
//
//   debug.dil.theme dark|light   Theme.dark from C++
//   debug.dil.mem   <anything>   log DIL's memory under "dilmem"
//   debug.dil.cache 0|1          draw static subtrees from their recordings, or
//                                paint them every frame -- what the two cost is
//                                measured by turning it off
//   debug.dil.layout 0|1         lay out only what changed, or the whole tree on
//                                every pass (dil::set_incremental_layout)
//   debug.dil.dyncache 0|1       keep any subtree that drew the same twice, or
//                                only dilc's static ones (P1)
//   debug.dil.partial 0|1        draw only what changed when the buffer kept the
//                                rest, or whole frames (P14)
//   debug.dil.fast 0|1           draw a spinner's frames by rewriting last frame's
//                                list, or build every frame (dil.h, "Fast frames")
//   debug.dil.flick 0|1          log every Flickable's motion under "dilflick"
struct DebugProps
{
    char theme[PROP_VALUE_MAX] = {};
    char mem[PROP_VALUE_MAX]   = {};
    char cache[PROP_VALUE_MAX] = {};
    char layout[PROP_VALUE_MAX] = {};
    char dyncache[PROP_VALUE_MAX] = {};
    char partial_[PROP_VALUE_MAX] = {};
    char fast[PROP_VALUE_MAX]     = {};
    char flick[PROP_VALUE_MAX]    = {};
    bool partial = true;

    static bool changed(const char* name, char (&last)[PROP_VALUE_MAX], char (&now)[PROP_VALUE_MAX])
    {
        memset(now, 0, sizeof now);
        __system_property_get(name, now);
        if (strcmp(now, last) == 0)
            return false;
        memcpy(last, now, sizeof last);
        return true;
    }

    void tick(const AppLoop& loop)
    {
        char v[PROP_VALUE_MAX];
        if (changed("debug.dil.theme", theme, v) && (strcmp(v, "dark") == 0 || strcmp(v, "light") == 0))
            app_ui::Theme::set_dark(v[0] == 'd');
        if (changed("debug.dil.mem", mem, v) && v[0])
            LogMemory(loop);
        if (changed("debug.dil.cache", cache, v) && v[0])
            dil::set_paint_caching(v[0] != '0');
        if (changed("debug.dil.layout", layout, v) && v[0])
            dil::set_incremental_layout(v[0] != '0');
        if (changed("debug.dil.dyncache", dyncache, v) && v[0])
            dil::set_dynamic_paint_caching(v[0] != '0');
        if (changed("debug.dil.partial", partial_, v) && v[0])
            partial = v[0] != '0';
        if (changed("debug.dil.fast", fast, v) && v[0])
            dil::set_fast_frames(v[0] != '0');
        if (changed("debug.dil.flick", flick, v))
            dil::set_flick_trace(v[0] && v[0] != '0'
                                     ? +[](const char* line) { __android_log_write(ANDROID_LOG_INFO, "dilflick", line); }
                                     : nullptr);
    }
};
DebugProps g_props;

// Time to first frame. From the process starting, which is what a person
// tapping the icon waits through, and from the Application being constructed,
// which is what this code controls. Logged once, under "dilstart".
void LogStartup(double shown_ms, double started_ms)
{
    double since_process = -1.0;
    if (FILE* f = fopen("/proc/self/stat", "r"))
    {
        // Field 22 is the start time in clock ticks since boot; the command
        // name in field 2 is in parentheses and may hold spaces.
        char buf[1024] = {};
        const size_t got = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[got] = 0;
        if (const char* p = strrchr(buf, ')'))
        {
            unsigned long long start_ticks = 0;
            int field = 2;
            for (const char* q = p + 1; *q && field < 22; ++q)
                if (*q == ' ' && ++field == 22)
                    start_ticks = strtoull(q + 1, nullptr, 10);
            timespec boot{};
            clock_gettime(CLOCK_BOOTTIME, &boot);
            const double now_boot_ms = (double)boot.tv_sec * 1000.0 + (double)boot.tv_nsec / 1e6;
            const double start_ms    = (double)start_ticks * 1000.0 / (double)sysconf(_SC_CLK_TCK);
            since_process = now_boot_ms - start_ms - (NowMs() - shown_ms);
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "dilstart",
                        "first frame shown %.1f ms after the app started, %.0f ms after the process started",
                        shown_ms - started_ms, since_process);
}

} // namespace

//-----------------------------------------------------------------------------
// EGL
//-----------------------------------------------------------------------------

void AppLoop::term_display()
{
    ready = false;

    // An instance a newer one has replaced tears down only what is its own:
    // the renderer and the EGLDisplay now serve the new activity.
    const bool current = g_current_app.load() == owner;

    // Every texture in the EGL context is about to go with it, DIL's pictures
    // and glyph pages included. Saying so is all it needs: each one uploads
    // again the next time it is drawn.
    if (current)
        dil::graphics_lost();

    if (display != EGL_NO_DISPLAY)
    {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        if (parked != EGL_NO_SURFACE) eglDestroySurface(display, parked);
        if (current)
            eglTerminate(display);
    }
    display = EGL_NO_DISPLAY;
    surface = EGL_NO_SURFACE;
    context = EGL_NO_CONTEXT;
    parked  = EGL_NO_SURFACE;
}

// The window goes -- the app left the screen, for the home screen or the
// recents -- and the context stays, current with no window. Coming back then
// needs a surface and nothing else: the pictures and glyph pages are still
// there to draw, where tearing the context down uploaded every one of them
// again (and could not let a picture's pixels go once uploaded). A frame run
// meanwhile (frame_without_surface) still uploads into it.
//
// Without a surfaceless context or a pbuffer for the config, everything goes,
// as for an instance a newer one has replaced, which keeps nothing.
void AppLoop::park_display()
{
    ready = false;
    if (display == EGL_NO_DISPLAY || context == EGL_NO_CONTEXT || g_current_app.load() != owner)
    {
        term_display();
        return;
    }
    bool kept = surfaceless && eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context);
    if (!kept)
    {
        const EGLint attrs[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
        parked = eglCreatePbufferSurface(display, config, attrs);
        kept   = parked != EGL_NO_SURFACE && eglMakeCurrent(display, parked, parked, context);
    }
    if (!kept)
    {
        LOGI("the GL context cannot be kept without a window; it goes with it");
        term_display();
        return;
    }
    if (surface != EGL_NO_SURFACE)
        eglDestroySurface(display, surface);
    surface = EGL_NO_SURFACE;
}

// A window again, for the context park_display() kept: a surface for it, and
// nothing uploaded again. False, with everything torn down for init_display()
// to start over, when the context did not survive the wait (EGL_CONTEXT_LOST)
// or the window takes no surface.
bool AppLoop::resume_display()
{
    EGLint native_visual = 0;
    eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &native_visual);
    ANativeWindow_setBuffersGeometry(app->window, 0, 0, native_visual);
    surface = eglCreateWindowSurface(display, config, app->window, nullptr);
    if (surface == EGL_NO_SURFACE || !eglMakeCurrent(display, surface, surface, context))
    {
        LOGI("the GL context did not outlive the window (EGL error 0x%x); starting a new one", eglGetError());
        term_display();
        return false;
    }
    if (parked != EGL_NO_SURFACE)
        eglDestroySurface(display, parked);
    parked = EGL_NO_SURFACE;
    eglSwapInterval(display, 1);
    damage.reset();   // a new surface: its buffers hold nothing yet
    ready = true;
    dirty = true;
    return true;
}

bool AppLoop::init_display()
{
    // The context kept while there was no window (park_display()).
    if (context != EGL_NO_CONTEXT && resume_display())
        return true;

    const EGLint config_attrs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
        EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
        EGL_RED_SIZE,   8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE,  8,
        EGL_DEPTH_SIZE, 0,
        EGL_NONE
    };
    const EGLint context_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };

    display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr))
    {
        LOGE("eglInitialize failed");
        return false;
    }

    // What park_display() keeps the context current on while there is no window.
    surfaceless = egl_has(display, "EGL_KHR_surfaceless_context");

    EGLint num_configs = 0;
    if (!eglChooseConfig(display, config_attrs, &config, 1, &num_configs) || num_configs < 1)
    {
        LOGE("no matching EGLConfig");
        term_display();
        return false;
    }

    // Match the window buffer format to the config we picked.
    EGLint native_visual = 0;
    eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &native_visual);
    ANativeWindow_setBuffersGeometry(app->window, 0, 0, native_visual);

    surface = eglCreateWindowSurface(display, config, app->window, nullptr);
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attrs);
    if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT ||
        !eglMakeCurrent(display, surface, surface, context))
    {
        LOGE("EGL surface/context creation failed");
        term_display();
        return false;
    }
    eglSwapInterval(display, 1);
    egl_damage.look(display);
    damage.reset();   // a new surface: its buffers hold nothing yet
    LOGI("partial redraw (P14): buffer age %s, partial update %s, swap with damage %s",
         egl_damage.age ? "yes" : "no", egl_damage.set ? "yes" : "no", egl_damage.swap ? "yes" : "no");

    // A new context holds none of what an old one did, whether or not the
    // old one's teardown has run yet: everything uploads again.
    dil::graphics_lost();

    dil::draw_shared().gl_keep_host_state = false;   // this context is ours alone
    if (!dil::gpu::init())
        LOGE("DIL's renderer could not start; the screen will be blank");

    // dil/support finds the phone's UI face and teaches the font system where
    // /system/fonts keeps the rest, so a screen can name a family --
    // "sans-serif", "serif", "monospace" or a real one -- and get it.
    if (!dil::android::use_system_fonts(16.0f * dil::android::scale()))
        LOGE("no usable font in /system/fonts; DIL will not render text");

    // The fonts the app bundled (FONTS in dil_android_app()), registered before
    // the first frame so every screen -- and the app font main.cpp named -- has
    // them at once. Once: a new window after a pause finds them already there.
    dil::load_bundled_fonts();

    ready = true;
    dirty = true;
    return true;
}

//-----------------------------------------------------------------------------
// The frame
//-----------------------------------------------------------------------------

// One frame: what changed goes through DIL, what it drew goes to the GPU, and
// what it asks of the next frame decides how long the loop sleeps.
void AppLoop::draw_frame()
{
    DIL_TRACE("dil frame");   // a system trace's view of the whole frame (dil_trace.h)
    const bool woken = dirty;
    dirty = false;

    const double now = NowSeconds();
    // The vsync this frame follows, when the choreographer said; the wall
    // clock snapped to the period otherwise.
    const float  dt  = pacer.step(now, vsync.last);
    last = now;

    owner->dt_  = dt;
    owner->now_ = now;
    ++owner->frames_;

    // This frame's clock, before anything runs in it: a frame task that asks
    // for a later frame (dil::after, a timer's retry) counts from now, not
    // from whenever the frame before this one was drawn.
    dil::set_frame_time(dt, now);

    EGLint fb_w = 0, fb_h = 0;
    eglQuerySurface(display, surface, EGL_WIDTH, &fb_w);
    eglQuerySurface(display, surface, EGL_HEIGHT, &fb_h);

    // Only fast animations asked for this frame -- a spinner turning -- and
    // nothing woke the loop or came due: last frame's draw list, with what
    // they move rewritten, instead of building the screen ("Fast frames" in
    // dil.h). Refused, it is built as any other.
    const bool due  = at < dil::kNever && now >= at;
    const bool try_fast = fast_next && !woken && !due && !owner->per_frame_ && fb_w == fast_fb_w &&
                          fb_h == fast_fb_h;
    const bool fast = try_fast && dil::fast_frame(dt);
    if (try_fast && !fast)
        ++g_frame_log.refused;
    double build_ms = 0.0;
    if (fast)
    {
        // What the fast animations asked of the next frame; `at` stays the
        // last full frame's.
        const dil::FrameWants w = dil::take_frame_wants();
        next      = w.next;
        fast_next = w.fast_only;
        if (w.at < at)
            at = w.at;
        if (next)
            vsync.ask();
        ++g_frame_log.fast;
    }
    else
    {
        // Work that finished off the frame thread and asked to be handed over
        // on it: a dil::net response, and whatever grows beside it. Before the
        // app's own callback and before the screen is built, so what arrived
        // is in this frame rather than the one after it. Costs an app that
        // uses none of it one comparison -- see dil::add_frame_task_hook().
        if (g_frame_log.force >= 3)
        {
            dil::relayout_all();
            dil::repaint_all();
        }
        // The build's steps, only while the frame log is on (off, a mark reads no clock).
        dil::phase_steps_use(g_frame_log.on ? &g_frame_log.steps : nullptr);
        dil::phase_begin();
        dil::run_frame_tasks();

        if (owner->per_frame_)
            owner->per_frame_(*owner, owner->per_frame_ctx_);

        // Picks up rotation and inset changes every few frames drawn; the
        // command handler also asks straight away when the window says
        // something moved.
        dil::android::poll();

        dil::set_display(dil::Rect{ 0.0f, 0.0f, (float)fb_w, (float)fb_h });

        // What a .dil reads as Screen.* -- the size, insets, density, font
        // scale and dark mode -- in dp. A no-op on a frame where none moved.
        dil::android::push_screen();

        // The configuration's density rather than one read at startup: the
        // display-size setting changes it without restarting the activity.
        dil::Frame f = dil::begin_fullscreen(dil::android::scale(), dil::android::safe_area());
        dil::phase_mark(dil::kPhaseHostBefore);
        const double built0 = NowMs();
        screen().build(f.ctx);
        build_ms = NowMs() - built0;
        dil::end(f);
        dil::phase_mark(dil::kPhaseEnd);
        ++g_frame_log.built;
        g_frame_log.built_sum += build_ms;
        ++(woken ? g_frame_log.woke : due ? g_frame_log.due : g_frame_log.asked);

        const dil::FrameWants w = dil::take_frame_wants();
        next      = w.next;
        at        = w.at;
        fast_next = w.fast_only;
        fast_fb_w = fb_w;
        fast_fb_h = fb_h;
        // Another frame straight after this one: hear when its vsync is.
        if (next)
            vsync.ask();

        // TalkBack's own view of the screen, pushed only when it actually
        // changed -- see dil::android::accessibility_push().
        dil::android::accessibility_push(screen().root());

        // The keys that frame routed go to the system now, as their handlers
        // left them: see process_input().
        dil::android::finish_keys();
        dil::phase_mark(dil::kPhaseHostAfter);
        dil::phase_steps_use(nullptr);   // this window's table: no one else's marks
        g_frame_log.paint_sum += dil::paint_ms_take();
        if (g_frame_log.force)
        {
            next      = true;
            fast_next = false;
            vsync.ask();
            if (g_frame_log.force >= 2)
                damage.reset();
        }
    }

    // What shows behind the status and navigation bars, where the screen is not
    // laid out: the theme's window colour, so a light app is not framed in black.
    const uint32_t bg = app_ui::Theme::window().u32();   // 0xAABBGGRR

    // Full screen, or with only the navigation bar hidden, the band above the
    // safe area (a camera cutout's, or the status bar's) takes
    // ApplicationWindow's topGapColor when one is set (dil_screen.h).
    // A translucent one shows over Theme.window.
    const bool     gap_mode  = dil::android::immersive() || dil::platform::hide_navigation();
    const uint32_t gap_color = gap_mode ? dil::platform::top_gap_color() : 0;
    const int      gap_px    = gap_color ? (int)(dil::android::safe_area().y + 0.5f) : 0;
    uint32_t       gap_rgb   = 0;
    if (gap_px > 0)
    {
        const uint32_t a = gap_color >> 24;
        for (int shift = 0; shift < 24; shift += 8)
        {
            const uint32_t c = (gap_color >> shift) & 0xFF, w = (bg >> shift) & 0xFF;
            gap_rgb |= ((c * a + w * (255 - a) + 127) / 255) << shift;
        }
    }

    // The bars' icons follow what is behind them, as on iOS: dark over a light
    // app. Without it the activity theme (Theme.NoTitleBar, a dark one) keeps
    // them white, unreadable over a white window.
    //
    // Edge to edge, what is behind the status bar is the app's own drawing --
    // a header reaching up to the top edge, a page drawn full bleed -- not
    // Theme.window: read from the frame itself, where the clock is and where
    // the battery is, on a frame that drew it all (a fast frame changes what
    // it animates, and keeps the last answer).
    {
        static float edge_lum = -1.0f;
        float        lum      = 0.0f;
        const int    bar_px   = dil::android::insets().top;
        if (dil::platform::edge_to_edge() && bar_px > 0)
        {
            if (!fast || edge_lum < 0.0f)
            {
                const float y = (float)bar_px * 0.5f;
                float       sum = 0.0f;
                for (const float fx : { 0.1f, 0.9f })
                {
                    const uint32_t c = dil::solid_color_at(dil::draw_list(), dil::Vec2((float)fb_w * fx, y), bg);
                    sum += 0.2126f * (float)(c & 0xFF) + 0.7152f * (float)((c >> 8) & 0xFF) +
                           0.0722f * (float)((c >> 16) & 0xFF);
                }
                edge_lum = sum * 0.5f;
            }
            lum = edge_lum;
        }
        else
        {
            edge_lum = -1.0f;
            const uint32_t under = gap_px > 0 ? gap_rgb : bg;
            lum = 0.2126f * (float)(under & 0xFF) + 0.7152f * (float)((under >> 8) & 0xFF) +
                  0.0722f * (float)((under >> 16) & 0xFF);
        }
        dil::android::set_light_system_bars(lum >= 128.0f);
    }

    // P14: what changed since the frame shown last -- the band's colour is
    // part of what was drawn, so a new one makes the whole frame new.
    bool all = false;
    const uint32_t      key     = bg ^ (gap_rgb * 0x9E3779B1u) ^ ((uint32_t)gap_px << 20);
    // A fast frame knows what it changed; a full one hashes the list to find it.
    const double        dmg0    = NowMs();
    const dil::ClipRect changed = fast ? damage.known(dil::fast_frame_damage(), all)
                                       : damage.frame(dil::draw_list(), fb_w, fb_h, key, all);
    if (!fast)
        g_frame_log.damage_sum += NowMs() - dmg0;
    if (!all && changed.empty())
    {
        // The screen already shows this frame: nothing to draw, nothing to swap.
        damage.not_shown();
        ++g_frame_log.skipped;
        g_frame_log.tick(NowMs());
        // Nothing swapped to wait on: the next frame waits for the vsync
        // asked for above (or a period, when none comes).
        if (next)
        {
            const double p = pacer.period() > 0.0 ? pacer.period() : 1.0 / 60.0;
            hold_until     = now + p;
            hold_vsync     = vsync.heard;
        }
        return;
    }
    hold_until = 0.0;
    EGLint age = 0;
    if (egl_damage.age && g_props.partial)
        eglQuerySurface(display, surface, EGL_BUFFER_AGE_EXT, &age);
    const dil::ClipRect need = damage.for_age(age, all);
    if (!all)
        ++g_frame_log.partial;
    g_frame_log.area += all ? 1.0
                            : (double)((need.x1 - need.x0) * (need.y1 - need.y0)) / ((double)fb_w * (double)fb_h);
    // GL's rows count from the bottom.
    auto gl_rect = [&](const dil::ClipRect& r, EGLint* out) {
        out[0] = (EGLint)floorf(r.x0);
        out[1] = fb_h - (EGLint)ceilf(r.y1);
        out[2] = (EGLint)ceilf(r.x1) - out[0];
        out[3] = (EGLint)ceilf(r.y1) - (EGLint)floorf(r.y0);
    };
    if (!all && egl_damage.set)
    {
        // Before anything is drawn: what the driver may leave as it was.
        EGLint r[4];
        gl_rect(need, r);
        egl_damage.set(display, surface, r, 1);
    }

    glViewport(0, 0, fb_w, fb_h);
    glEnable(GL_SCISSOR_TEST);
    if (all)
        glScissor(0, 0, fb_w, fb_h);
    else
    {
        EGLint r[4];
        gl_rect(need, r);
        glScissor(r[0], r[1], r[2], r[3]);
    }
    glClearColor((float)(bg & 0xFF) / 255.0f, (float)((bg >> 8) & 0xFF) / 255.0f,
                 (float)((bg >> 16) & 0xFF) / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (gap_px > 0)
    {
        // The band, where the frame redraws it.
        GLint x0 = 0, y0 = fb_h - gap_px, x1 = fb_w, y1 = fb_h;   // GL counts up from the bottom
        if (!all)
        {
            EGLint r[4];
            gl_rect(need, r);
            x0 = std::max<GLint>(x0, r[0]);
            y0 = std::max<GLint>(y0, r[1]);
            x1 = std::min<GLint>(x1, r[0] + r[2]);
            y1 = std::min<GLint>(y1, r[1] + r[3]);
        }
        if (x1 > x0 && y1 > y0)
        {
            glScissor(x0, y0, x1 - x0, y1 - y0);
            glClearColor((float)(gap_rgb & 0xFF) / 255.0f, (float)((gap_rgb >> 8) & 0xFF) / 255.0f,
                         (float)((gap_rgb >> 16) & 0xFF) / 255.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
        }
    }
    glDisable(GL_SCISSOR_TEST);

    // Only the damage is drawn when the buffer kept the rest; cleared above.
    dil::DrawShared& shared = dil::draw_shared();
    shared.partial       = !all;
    shared.damage        = need;
    shared.partial_clear = false;
    const double gpu0 = NowMs();
    {
        DIL_TRACE("gpu submit");
        dil::gpu::render(dil::draw_list(), fb_w, fb_h);
    }
    shared.partial       = false;
    shared.partial_clear = true;
    const double swap0 = NowMs();
    EGLBoolean shown;
    {
        DIL_TRACE("swap");
        if (!all && egl_damage.swap)
        {
            EGLint r[4];
            gl_rect(changed, r);
            shown = egl_damage.swap(display, surface, r, 1);
        }
        else
            shown = eglSwapBuffers(display, surface);
    }
    const double swapped = NowMs();

    // The context was lost after all -- the system reclaimed it while it was
    // kept (park_display()), or the GPU was reset: a new one, and everything
    // uploads again into it.
    if (!shown && eglGetError() == EGL_CONTEXT_LOST)
    {
        LOGI("the GL context was lost; starting a new one");
        term_display();
        if (app->window)
            init_display();
        return;
    }

    if (!first_shown)
    {
        first_shown = true;
        LogStartup(swapped, started_ms);
    }
    g_frame_log.add(build_ms, swap0 - gpu0, swapped - swap0);
    hint.frame(swapped - now * 1000.0, pacer.period(), swapped);
    // What moves dil::globals_epoch() shows in a trace: while it stands still, components
    // at rest and hidden ones skip their polls (dil.h).
    if (dil::trace::enabled())
        dil::trace::counter("dil globals epoch", (long long)dil::globals_epoch());
    g_frame_log.tick(swapped);
    g_props.tick(*this);
}

// One DIL frame with nothing to draw it into, run the moment the app is
// stopped. The loop draws nothing while there is no window, so without this a
// screen's onSuspended -- its chance to save before Android may kill the
// process -- would only run once the app came back, if it ever did. Nothing is
// drawn: the draw list is built and dropped. A picture or glyph it uploads goes
// into the context park_display() kept, or, when none could be kept, is
// declined by DIL's backend, which has no context (dil::graphics_lost()).
void AppLoop::frame_without_surface()
{
    dil::Frame f = dil::begin_fullscreen(dil::android::scale(), dil::android::safe_area());
    screen().build(f.ctx);
    dil::end(f);
    dil::take_frame_wants();   // nothing is drawn until there is a window again
    dil::android::finish_keys();
    dil::settings::flush();    // whatever onSuspended persisted, on disk now
}

// How long the loop may sleep: not at all when a frame is due, until the time
// the last frame asked to be woken at, or until something happens.
int AppLoop::sleep_ms() const
{
    if (!ready)
        return -1;
    if (dirty)
        return 0;
    // Held after a skipped frame: until the vsync callback wakes the loop, or
    // the period runs out -- whichever is first, and never past `at`.
    const double until = next ? (held() ? hold_until : 0.0) : at;
    if (next && until <= 0.0)
        return 0;
    if (until >= dil::kNever)
        return -1;
    const double soonest = until < at ? until : at;
    const double ms      = (soonest - NowSeconds()) * 1000.0;
    if (ms <= 0.0)
        return 0;
    return ms > 3600000.0 ? 3600000 : (int)ceil(ms);
}

bool AppLoop::frame_due() const
{
    return ready && (dirty || (next && !held()) || (at < dil::kNever && NowSeconds() >= at));
}

//-----------------------------------------------------------------------------
// Glue callbacks
//-----------------------------------------------------------------------------

namespace {

void OnAppCmd(android_app* app, int32_t cmd)
{
    AppLoop* loop = loop_of(app);
    if (!loop)
        return;

    // Every command can change what is on screen -- a window, a size, a
    // lifecycle state a screen shows -- so each earns a frame.
    loop->dirty = true;

    switch (cmd)
    {
    case APP_CMD_INIT_WINDOW:
        if (app->window)
        {
            loop->init_display();
            dil::set_host_pumping(true);
        }
        break;
    case APP_CMD_TERM_WINDOW:
        dil::set_host_pumping(false);
        loop->park_display();   // the context stays for the next window
        break;

    // The window or the part of it the activity may use moved: rotation, a
    // split screen, the cutout. Ask for the insets now rather than a few
    // frames from now, since there may not be a few frames.
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONTENT_RECT_CHANGED:
        dil::android::refresh_insets();
        break;

    // Rotation, dark mode, the font-size and display-size settings: the
    // manifest's configChanges keeps the activity alive through them, and DIL
    // re-lays out in the next frame instead.
    case APP_CMD_CONFIG_CHANGED:
        dil::android::config_changed();
        dil::android::refresh_insets();
        break;

    case APP_CMD_START:        loop->started = true;  loop->push_lifecycle(); break;
    case APP_CMD_RESUME:       loop->resumed = true;  loop->push_lifecycle(); break;
    case APP_CMD_GAINED_FOCUS: loop->focused = true;  loop->push_lifecycle(); break;
    case APP_CMD_LOST_FOCUS:   loop->focused = false; loop->push_lifecycle(); break;
    case APP_CMD_PAUSE:        loop->resumed = false; loop->push_lifecycle(); break;
    case APP_CMD_STOP:
        loop->started = false;
        // A replaced instance's screen is not the one DIL's input, keys and
        // lifecycle now belong to: building it would finish the new screen's
        // held keys and tell it the app stopped.
        if (g_current_app.load() != loop->owner)
            break;
        loop->push_lifecycle();
        loop->frame_without_surface();
        break;
    case APP_CMD_SAVE_STATE:
        dil::settings::flush();
        // Instance state, kept by the system for a task it kills and brings
        // back (a Navigator with `persist`): the glue hands this buffer to the
        // activity, which frees it. Nothing asked for it, nothing is written.
        {
            std::string state;
            if (dil::settings::save_state(state) && !state.empty())
            {
                void* buf = malloc(state.size());
                if (buf)
                {
                    memcpy(buf, state.data(), state.size());
                    app->savedState     = buf;
                    app->savedStateSize = state.size();
                }
            }
        }
        break;
    // The system wants memory back: the caches DIL can rebuild go (shared with iOS's memory warning).
    case APP_CMD_LOW_MEMORY:   dil::app::low_memory(); loop->dirty = true; break;
    default:
        break;
    }
}

// Every pointer goes to DIL. A key DIL has a name for is held by
// dil::android::hold_key() before it gets here; what reaches this is the rest,
// which the system has.
int32_t OnInputEvent(android_app* app, AInputEvent* event)
{
    AppLoop* loop = loop_of(app);
    if (!loop || !loop->ready)
        return 0;
    // An instance a newer activity has replaced hears nothing: DIL's input
    // state is the process's, and it now belongs to the new screen.
    if (g_current_app.load() != loop->owner)
        return 0;
    if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_MOTION)
    {
        dil::android::forward_motion(event);
        return 1;
    }
    return 0;
}

// The glue's input pump, but a key the DIL screen takes is not finished here:
// DIL holds it until the next frame has routed it, and finishes it then as its
// handlers left it -- the rule for Back and the volume keys.
void ProcessInput(android_app* app, android_poll_source*)
{
    AppLoop*     loop  = loop_of(app);
    AInputEvent* event = nullptr;
    while (AInputQueue_getEvent(app->inputQueue, &event) >= 0)
    {
        if (loop)
            loop->dirty = true;
        if (AInputQueue_preDispatchEvent(app->inputQueue, event))
            continue;   // the IME has it first: Back closes the keyboard
        if (loop && loop->ready && dil::android::hold_key(app->inputQueue, event))
            continue;
        AInputQueue_finishEvent(app->inputQueue, event, OnInputEvent(app, event));
    }
}

// The glue's command pump, and one thing more: keys DIL still holds are let go
// before the window or the input queue goes away, while their queue exists.
void ProcessCmd(android_app* app, android_poll_source*)
{
    const int8_t cmd = android_app_read_cmd(app);
    if (cmd == APP_CMD_INPUT_CHANGED || cmd == APP_CMD_TERM_WINDOW || cmd == APP_CMD_DESTROY)
        dil::android::release_keys(false);
    android_app_pre_exec_cmd(app, cmd);
    if (app->onAppCmd)
        app->onAppCmd(app, cmd);
    android_app_post_exec_cmd(app, cmd);
}

} // namespace

//-----------------------------------------------------------------------------
// Application
//-----------------------------------------------------------------------------

// The host's entry: what the Application's constructor used to be, run before
// the app is handed the Application. A friend of Application, so the object
// stays impossible for an app to make.
struct AppHost
{
    static void enter(android_app* app)
    {
        Application self;
        self.native_     = app;
        self.started_ms_ = NowMs();
        {
            std::lock_guard<std::mutex> hold(g_dil_lock);
            g_current_app.store(&self);

            // Also points dil::wake_host() at this thread's looper, so work
            // finished elsewhere wakes the loop below out of its sleep.
            dil::android::attach(app->activity);
            dil::android::accessibility_init();

            // Where `persist property` keeps what survives a restart -- a file
            // in the app's internal storage. Opened before any screen is built,
            // since building one is when a persisted property is read back.
            dil::android::open_settings();
        }
        // The system's language, followed unless the app chooses one.
        dil::i18n::host_start();
#if DIL_INBOUND
        // LINKS / SHARE_IN: what DilInbound queued -- the link or share that
        // started the app now, the rest each time it comes to the front.
        dil::platform::inbound_host_start();
#endif
        dil_main(self);
    }
};

Application::~Application()
{
    // The screen is deliberately not destroyed: it is never torn down while the
    // process lives, and by the time an Application goes away the activity is
    // already being destroyed.
}

float Application::scale() const { return dil::android::scale(); }

Rect Application::safe_area() const { return dil::android::safe_area(); }

void Application::request_frame()
{
    // Only the wake: this may be called from any thread, and the loop's own
    // state is its thread's. take_wake() marks the frame dirty on the loop's
    // side once ALooper_pollOnce() returns.
    dil::android::wake();
}

void Application::quit()
{
    android_app* const app_ = android();
    if (app_ && app_->activity)
        ANativeActivity_finish(app_->activity);
}

int Application::run_(Factory create, FrameFn per_frame, void* per_frame_ctx)
{
    android_app* const app_ = android();
    AppLoop loop;
    loop.owner      = this;
    loop.app        = app_;
    loop.started_ms = started_ms_;

    loop_          = &loop;
    per_frame_     = per_frame;
    per_frame_ctx_ = per_frame_ctx;

    // The app's screen, built now rather than at static-init time: building it
    // is when its `persist property`s are read back, and the settings store is
    // open by here. Never destroyed.
    {
        std::lock_guard<std::mutex> hold(g_dil_lock);
        screen_ = create();
#if defined(DIL_INSPECT)
        dil::inspect::start(screen_);   // the live inspector
#endif
    }

    app_->userData             = &loop;
    app_->onAppCmd             = OnAppCmd;
    app_->onInputEvent         = OnInputEvent;
    app_->inputPollSource.process = ProcessInput;
    app_->cmdPollSource.process   = ProcessCmd;

    for (;;)
    {
        // Sleep until something happens or the screen's next change is due;
        // then take everything that is waiting before drawing.
        int timeout = loop.sleep_ms();
        // A replaced instance only waits for its destroy, so it never wakes on
        // a frame timer of its own.
        if (g_current_app.load() != this)
            timeout = -1;
        int events;
        android_poll_source* source;
        while (ALooper_pollOnce(timeout, nullptr, &events, (void**)&source) >= 0)
        {
            if (source)
            {
                std::lock_guard<std::mutex> hold(g_dil_lock);
                source->process(app_, source);
            }
            if (app_->destroyRequested)
            {
                std::lock_guard<std::mutex> hold(g_dil_lock);
                loop.term_display();
                // Only the current instance unhooks the platform glue: a
                // newer one has already attached its own.
                const dil::Application* self_ = this;
                if (g_current_app.compare_exchange_strong(self_, nullptr))
                    dil::android::detach();
                app_->userData = nullptr;
                loop_          = nullptr;
                // dil/support attached this thread to the VM for its JNI; a
                // thread that ends attached takes the process down with it.
                app_->activity->vm->DetachCurrentThread();
                return 0;
            }
            timeout = 0;
        }
        if (dil::android::take_wake())
            loop.dirty = true;
        // Replaced by a newer activity in this process: it draws nothing more
        // -- the renderer, the pictures and the input are the new screen's --
        // and only waits for Android to destroy it.
        if (g_current_app.load() != this)
            continue;
        if (loop.frame_due())
        {
            std::lock_guard<std::mutex> hold(g_dil_lock);
            // Asked again under the lock: a newer instance may have taken
            // over while this one waited for it.
            if (g_current_app.load() == this)
                loop.draw_frame();
        }
    }
}

} // namespace dil

// The NDK glue's entry point, on the thread it made for the activity. Every DIL
// app has this one; what is the app's own is dil_main().
extern "C" void android_main(android_app* a)
{
#if defined(DIL_DEBUG_BUILD)
    dil::debug_wait::hold();   // debug.dil.wait
#endif
    // What the system kept for a task it killed and restored, read before the
    // glue frees it on the first resume.
    if (a->savedState && a->savedStateSize)
        dil::settings::set_restored_state(a->savedState, a->savedStateSize);
    dil::AppHost::enter(a);
}
