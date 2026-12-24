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

#include <dirent.h>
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
#include "dil/runtime/dil_host_loop.h"
#include "dil/support/dil_egl_damage.h"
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

// Whether display `d` has the EGL extension `name` (dil_egl_damage.h: as a whole word).
bool egl_has(EGLDisplay d, const char* name)
{
    return dil::egl_damage::has_extension(eglQueryString(d, EGL_EXTENSIONS), name);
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

    // Which of them the display has, and their entry points: the choice is every EGL
    // host's (dil_egl_damage.h); the calls are this one's.
    void look(EGLDisplay d)
    {
        const dil::egl_damage::Caps c = dil::egl_damage::caps(eglQueryString(d, EGL_EXTENSIONS));
        age  = c.age;
        set  = c.set_proc ? (Rects)eglGetProcAddress(c.set_proc) : nullptr;
        swap = c.swap_proc ? (Rects)eglGetProcAddress(c.swap_proc) : nullptr;
    }
};

struct AChoreographer;
typedef void (*FrameCb64)(int64_t frame_ns, void* data);
typedef void (*FrameCbLong)(long frame_ns, void* data);
typedef void (*RateCb)(int64_t vsync_period_ns, void* data);

struct Vsync
{
    AChoreographer* (*get_instance)()                                      = nullptr;
    void (*post64)(AChoreographer*, FrameCb64, void*)                      = nullptr;
    void (*post_long)(AChoreographer*, FrameCbLong, void*)                 = nullptr;
    bool     looked  = false;
    bool     pending = false;   // a callback asked for and not yet heard
    double   last    = 0.0;     // the latest vsync heard, seconds
    uint32_t heard   = 0;       // how many have been heard
    uint32_t* beat   = nullptr; // the loop's count of them (FrameSchedule::beat), kept in step

    // The display's refresh period, seconds; 0 until it is known. The pacer
    // used to learn it from the frames' own steps, which is the frames' rate,
    // not the display's: an app whose frames took two periods each taught it
    // a period twice too long, and what is sized by the period -- the
    // performance hint's target, a skipped frame's hold, whether frames can
    // keep up at all (FrameDivisor) -- was sized wrong. The choreographer
    // says it where it can (AChoreographer_registerRefreshRateCallback, API
    // 30), and again when the display changes rate; before that, and where it
    // cannot, the vsyncs' own times do -- the shortest step between two of
    // them, since every other is a whole number of those.
    void (*register_rate)(AChoreographer*, RateCb, void*) = nullptr;
    double   period     = 0.0;
    bool     rate_asked = false;
    bool     rate_told  = false;

    static void rate(int64_t period_ns, void* data)
    {
        Vsync* v = (Vsync*)data;
        if (period_ns > 2000000 && period_ns < 100000000)
        {
            v->period    = (double)period_ns / 1e9;
            v->rate_told = true;
        }
    }

    static void heard64(int64_t ns, void* data)
    {
        Vsync*       v = (Vsync*)data;
        const double t = (double)ns / 1e9;
        // (Told by the choreographer: not guessed.)
        if (!v->rate_told && v->last > 0.0)
        {
            const double d = t - v->last;
            if (d > 0.002 && d < 0.1)
            {
                // Shorter than what is known: that is the period. About the
                // same: followed (a little, each time). A multiple of it: a
                // vsync or more went unheard between the two, which says nothing.
                if (v->period <= 0.0 || d < 0.8 * v->period)
                    v->period = d;
                else if (d < 1.2 * v->period)
                    v->period += 0.1 * (d - v->period);
            }
        }
        v->pending = false;
        v->last    = t;
        ++v->heard;
        if (v->beat)
            *v->beat = v->heard;
    }
    static void heard_long(long ns, void* data) { heard64((int64_t)ns, data); }

    // Asks for the next vsync's time. False when the platform cannot say:
    // no callback is coming.
    bool ask()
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
                register_rate = (void (*)(AChoreographer*, RateCb, void*))dlsym(
                    lib, "AChoreographer_registerRefreshRateCallback");
            }
        }
        if (pending)
            return true;
        if (!get_instance || (!post64 && !post_long))
            return false;
        AChoreographer* ch = get_instance();   // this thread's: it has a looper
        if (!ch)
            return false;
        if (!rate_asked && register_rate)
        {
            rate_asked = true;
            register_rate(ch, &Vsync::rate, this);
        }
        pending = true;
        if (post64)
            post64(ch, &Vsync::heard64, this);
        else
            post_long(ch, &Vsync::heard_long, this);
        return true;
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
    double    swept_ms  = 0.0;    // when the other threads were last looked over (free_others())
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
        // What the thread may run on as it is: what it goes back to, and the
        // most the bigger cores are chosen from.
        CPU_ZERO(&all);
        if (sched_getaffinity(0, sizeof(cpu_set_t), &all) != 0)
            return;
        CPU_ZERO(&big);
        int nbig = 0, nall = 0;
        for (int i = 0; i < n; ++i)
        {
            if (!CPU_ISSET(i, &all))
                continue;
            ++nall;
            if (cap[i] > lo)
            {
                CPU_SET(i, &big);
                ++nbig;
            }
        }
        have_big = nbig > 0 && nbig < nall;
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
            if (!on)
                free_others();
        }
        else if (on)
            have_big = false;   // refused: not asked again
    }

    // A thread started by the frame thread while it is kept on the bigger
    // cores is born kept on them, and nothing ever lets it go: a worker, a
    // decoder, a Java thread made under a JNI call. So each other thread of
    // the process found with exactly that set is given the whole one back --
    // when the frame thread is let go itself, and once a second while it is
    // kept.
    void free_others()
    {
        swept_ms = NowMs();
        DIR* d = opendir("/proc/self/task");
        if (!d)
            return;
        const pid_t self = gettid();
        while (const dirent* e = readdir(d))
        {
            const pid_t tid = (pid_t)atoi(e->d_name);
            if (tid <= 0 || tid == self)
                continue;
            cpu_set_t has;
            CPU_ZERO(&has);
            if (sched_getaffinity(tid, sizeof(cpu_set_t), &has) == 0 && CPU_EQUAL(&has, &big))
                sched_setaffinity(tid, sizeof(cpu_set_t), &all);
        }
        closedir(d);
    }

    // Kept on the bigger cores until when (ms), or 0: what the loop's sleep is
    // cut short for, so a thread gone idle is let go too.
    double kept_until() const { return pinned ? until_ms : 0.0; }

    // No frame was shown: the thread is let go once its time has passed.
    void rest(double now_ms)
    {
        if (!pinned)
            return;
        if (now_ms > until_ms)
            pin(false);
        else if (now_ms - swept_ms > 1000.0)
            free_others();
    }

    // One frame's work on the frame thread -- built, drawn and handed to the
    // display, without any wait for the display itself -- at `now_ms`.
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
            if (pinned && now_ms - swept_ms > 1000.0)
                free_others();
        }
        else
            rest(now_ms);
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

// dirty / next / at / hold_until / fast_next, and what they make of a frame's
// wants, are the FrameSchedule's (dil_host_loop.h), as every host's: a frame
// is drawn when something marked the screen dirty or the last frame asked for
// one, and otherwise the loop sleeps in ALooper_pollOnce() and nothing runs.
struct AppLoop : dil::host::FrameSchedule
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

    double last   = 0.0;     // when the last frame was drawn
    bool   posted = false;   // the wake was a posted task's (the frame log's `post`)

    // A frame that changed nothing on screen is not swapped, and the swap is
    // what held the loop to the display: an animation nobody can see (a
    // spinner on a page out of view) then rebuilt the screen back to back, a
    // whole core (an app, 2026-10-20). So a skipped frame that wants the
    // next holds it until the next vsync is heard, or a period has passed
    // (FrameSchedule::hold; its `beat` is the count of vsyncs heard).
    bool held() const { return FrameSchedule::held(NowSeconds()); }

    // A frame is started when a vsync is heard, one frame a vsync, whatever
    // asked for it. Started the moment it was asked for instead, frames went
    // to the display faster than it took them whenever two fell in one
    // period (a touch, then the animation it started), and from then on every
    // frame was built and then waited most of a period for a buffer to draw
    // into: on screen a period older than it need be, with the wait counted
    // as the frame's work (measured 2026-12-22: 15 ms of a 16.7 ms period,
    // after a 0.6 ms build). The wait is now before the build, in the loop's
    // sleep, where input still arrives.
    //
    // `used_vsync` is the vsync the last frame was started for and
    // `wait_since` when a due frame began waiting for the next: it is drawn
    // anyway two periods on (a display that is off sends none), and at once
    // where there is no choreographer -- the swap paces the loop then, as it
    // did. `debug.dil.vsyncpace 0` turns it off, to compare.
    uint32_t used_vsync = 0;
    double   wait_since = 0.0;
    bool wait_vsync();

    // Frames that cannot keep up with the display (dil_pacing.h,
    // FrameDivisor). A frame starts at the first vsync heard after the one
    // before it was done, so frames of one steady cost are shown evenly by
    // themselves -- each two periods after the last, when they cost a period
    // and a half. Frames whose cost wanders about a period are not: one makes
    // its vsync and the next misses it, and they go up one period apart, then
    // two, then one, in no order, which looks rougher than the same animation
    // shown evenly at half the rate. So, as the Windows host does with its
    // presents, a frame is started `frame_every()` periods after the one
    // before it while the frames cost about that much -- by the vsyncs' own
    // times, since one that passes while a frame is built is not heard -- and
    // since dt runs from vsync to vsync the animations step by as many
    // periods without being told. `debug.dil.divisor 0`: the first vsync
    // heard, as before.
    dil::FrameDivisor divisor;
    double   used_vsync_time = 0.0;   // the time of the vsync the last frame was started for
    double   refresh = 0.0;     // the display's period as the pacer last had it
    bool     in_run  = false;   // this frame follows another closely: one of a run (an animation, a drag)
    uint32_t frame_every() const;
    double   period() const { return pacer.period() > 0.0 ? pacer.period() : 1.0 / 60.0; }
    // When a frame waiting for its vsync is drawn anyway.
    double   wait_limit() const { return wait_since + 2.0 * period() * frame_every(); }
    void     note_cost(double seconds);

    // debug.dil.pace 1: a line a frame -- how long after the one before it
    // began, its dt, whether it waited for a vsync, what became of it and how
    // long its swap took (dil_host_loop.h, as the Windows host's DIL_PACE).
    dil::host::PaceTrace pace_trace;

    // Swaps that failed in a row, for a reason other than a lost context: when the next is tried
    // (dil_host_loop.h, as the Windows and Linux hosts' presents).
    dil::host::PresentRetry swap_retry;

    // The window's size while the surface has not taken it yet, and the
    // frames drawn to make it (draw_frame(), after the swap).
    int32_t chase_w = 0, chase_h = 0;
    int     chase_tries = 0;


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
    bool open_display(bool with_window);
    void prepare_display();
    bool resume_display();
    void park_display();
    void term_display();
    void draw_frame();
    void frame_without_surface();
    void idle_frame();
    int  sleep_ms() const;
    bool frame_due() const { return ready && due(NowSeconds()); }
};

namespace {

AppLoop* loop_of(android_app* app) { return (AppLoop*)app->userData; }

//-----------------------------------------------------------------------------
// Frame timings and debug switches
//-----------------------------------------------------------------------------

// The frame log and the debug switches, as every host's (dil_host_loop.h).
// The switches are system properties here -- debug.dil.<name> for the switch
// <name>, set with `adb shell setprop` -- read while the app runs, a few
// times a second in which frames are made (a property is a shared-memory
// read), and acted on when one changes. An idle app makes no frames, so a
// check sets the property and then wakes the app with any input
// (tests/runtime-platform uses a Shift key press).
//
//   debug.dil.frames 1           the frame log, under "dilframe"
//   debug.dil.force 1|2|3        every frame built; 2 and drawn whole; 3 and
//                                every layout and recording thrown away first
//                                (tools/scene-graph-measure)
//   debug.dil.pace 1             a line a frame: how it was paced
//   debug.dil.partial 0|1        draw only what changed when the buffer kept
//                                the rest, or whole frames (P14)
//   debug.dil.fast 0|1           draw a spinner's frames by rewriting last
//                                frame's list, or build every frame
//   debug.dil.divisor 0|1        show frames that cannot keep up every second
//                                (third, fourth) vsync, evenly, or start one
//                                at every vsync whatever they cost
//   debug.dil.cache 0|1          draw static subtrees from their recordings,
//                                or paint them every frame
//   debug.dil.dyncache 0|1       keep any subtree that drew the same twice,
//                                or only dilc's static ones (P1)
//   debug.dil.layout 0|1         lay out only what changed, or the whole tree
//   debug.dil.flick 0|1          log every Flickable's motion under "dilflick"
//   debug.dil.theme dark|light   Theme.dark from C++
//   debug.dil.mem <anything>     log DIL's memory under "dilmem"
//
// and two of this host's own:
//
//   debug.dil.vsyncpace 0|1      start each frame when a vsync is heard, or the
//                                moment it is asked for (AppLoop::wait_vsync)
//   debug.dil.bigcores 0|1       see PerfHint
//   debug.dil.cost <ms>          for tests: every frame takes this much longer
//                                (a busy loop), to see how a slow app is paced
//                                without having one -- the Windows host's
//                                DIL_FRAME_COST_MS
dil::host::FrameLog g_frame_log;
dil::PhaseSteps     g_steps;   // the builds' steps (dil::phase_mark), while the log is on

struct DebugProps : dil::host::Switches
{
    bool   pace_vsync = true;   // debug.dil.vsyncpace
    double cost_ms    = 0.0;    // debug.dil.cost
    double read_ms    = -1e9;   // when they were last read

    static void from_property(const char* name, char* out)
    {
        char prop[64];
        snprintf(prop, sizeof prop, "debug.dil.%s", name);
        __system_property_get(prop, out);   // (PROP_VALUE_MAX is Switches::kValue)
    }

    void tick(const AppLoop& loop, double now_ms)
    {
        if (now_ms - read_ms < 250.0)
            return;
        read_ms = now_ms;
        flick   = +[](const char* line) { __android_log_write(ANDROID_LOG_INFO, "dilflick", line); };
        read(&from_property);
        g_frame_log.on    = frames;
        g_frame_log.force = force;
        char v[PROP_VALUE_MAX] = {};
        __system_property_get("debug.dil.vsyncpace", v);
        pace_vsync = v[0] != '0';
        char c[PROP_VALUE_MAX] = {};
        __system_property_get("debug.dil.cost", c);
        cost_ms = c[0] ? atof(c) : 0.0;
        if (theme_changed)
        {
            theme_changed = false;
            app_ui::Theme::set_dark(theme[0] == 'd');
        }
        if (mem_changed)
        {
            mem_changed = false;
            const struct mallinfo mi = mallinfo();
            dil::host::log_memory(loop.screen().root(), (long long)mi.uordblks);
        }
    }
};
static_assert(PROP_VALUE_MAX <= dil::host::Switches::kValue, "a property's value fits a switch's");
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
        // (The one it is parked on already, when there is one: parked twice running -- or
        // prepared before a window that never came -- made a second and lost the first.)
        const EGLint attrs[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
        if (parked == EGL_NO_SURFACE)
            parked = eglCreatePbufferSurface(display, config, attrs);
        kept = parked != EGL_NO_SURFACE && eglMakeCurrent(display, parked, parked, context);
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
    swap_retry.shown();   // ...and has failed no swap: the last window's failures are not its own
    ready = true;
    dirty = true;
    return true;
}

// The display, the config, the context and everything made in it once -- DIL's renderer (its
// shaders), the system's fonts and the app's own. With a window: current on a surface for it,
// ready to draw. Without one (`with_window` false): current on nothing
// (EGL_KHR_surfaceless_context) or on a 1 x 1 pbuffer, exactly as park_display() leaves a
// context whose window went -- resume_display() then only has to make the surface. False, with
// everything torn down, when it cannot be had.
bool AppLoop::open_display(bool with_window)
{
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
        display = EGL_NO_DISPLAY;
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

    context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_attrs);
    bool current = false;
    if (with_window)
    {
        // Match the window buffer format to the config we picked.
        EGLint native_visual = 0;
        eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &native_visual);
        ANativeWindow_setBuffersGeometry(app->window, 0, 0, native_visual);
        surface = eglCreateWindowSurface(display, config, app->window, nullptr);
        current = surface != EGL_NO_SURFACE && context != EGL_NO_CONTEXT &&
                  eglMakeCurrent(display, surface, surface, context);
        if (!current)
            LOGE("EGL surface/context creation failed");
    }
    else if (context != EGL_NO_CONTEXT)
    {
        current = surfaceless && eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context);
        if (!current)
        {
            const EGLint attrs[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
            parked  = eglCreatePbufferSurface(display, config, attrs);
            current = parked != EGL_NO_SURFACE && eglMakeCurrent(display, parked, parked, context);
        }
    }
    if (!current)
    {
        term_display();
        return false;
    }
    egl_damage.look(display);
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
    return true;
}

// Before the first window comes. Android makes the activity's window on its own thread while
// this one waits in the loop, and everything above but the surface needs no window: done now,
// the first frame waits for a surface and nothing else, where it used to start with the
// display, the context, the renderer's shaders and the fonts (as the Windows host makes its
// device while its window is made). Where a context cannot be current without a window
// (no surfaceless context and no pbuffer for the config) nothing is kept, and the window's
// arrival does it all, as before.
void AppLoop::prepare_display()
{
    if (context != EGL_NO_CONTEXT || app->window)
        return;
    const double t0 = NowMs();
    if (open_display(false))
        LOGI("the renderer was started before the window came (%.1f ms)", NowMs() - t0);
}

bool AppLoop::init_display()
{
    // The context kept while there was no window (park_display()), or made before the first
    // one (prepare_display()).
    if (context != EGL_NO_CONTEXT && resume_display())
        return true;
    if (!open_display(true))
        return false;
    eglSwapInterval(display, 1);
    damage.reset();   // a new surface: its buffers hold nothing yet
    swap_retry.shown();   // ...and has failed no swap: the last window's failures are not its own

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
    const bool woken      = dirty;
    const bool was_posted = posted;
    dirty  = false;
    posted = false;
    const bool waited_vsync = wait_since > 0.0;
    used_vsync      = vsync.heard;   // this frame is that vsync's (wait_vsync())
    used_vsync_time = vsync.last;
    wait_since      = 0.0;

    const double now = NowSeconds();
    // The vsync this frame follows, when the choreographer said; the wall
    // clock snapped to the period otherwise.
    if (vsync.period > 0.0)
        pacer.set_period(vsync.period);   // the display's own, not one learned from the frames (Vsync::period)
    const float  dt  = pacer.step(now, vsync.last);
    in_run = last > 0.0 && dil::host::frame_in_run(now - last, refresh, (int)frame_every());
    last   = now;
    // (Another rate -- 120 Hz to 60, a saver: what the frames cost is judged afresh.)
    dil::host::divisor_period(divisor, refresh, pacer.period());
    g_frame_log.paced((int)frame_every(), (double)dt * 1000.0);
    if (g_props.cost_ms > 0.0)
        for (const double until = NowMs() + g_props.cost_ms; NowMs() < until;) {}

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
    if (fb_w <= 0 || fb_h <= 0)
    {
        // Nothing to draw into yet, or any more. Nothing is asked of the next
        // frame either, or the loop would come straight back here: the
        // command that gives the surface a size earns the frame. That goes
        // for a time asked for (a past `at` left standing woke the loop at
        // every vsync) and for what was asked between frames, which nothing
        // else takes while no frame is built.
        dil::take_frame_wants();
        drop();
        return;
    }

    // Only fast animations asked for this frame -- a spinner turning -- and
    // nothing woke the loop or came due: last frame's draw list, with what
    // they move rewritten, instead of building the screen ("Fast frames" in
    // dil.h). Refused, it is built as any other.
    const bool   due      = timed(now);
    const bool   try_fast = may_fast(woken, due, fb_w, fb_h, owner->per_frame_ != nullptr);
    const double fast0    = NowMs();
    const bool   fast     = try_fast && dil::fast_frame(dt);
    if (try_fast)
        g_frame_log.fast_frame(NowMs() - fast0, fast);
    double build_ms = 0.0;
    if (fast)
    {
        // What the fast animations asked of the next frame; `at` stays the
        // last full frame's.
        take_fast(dil::take_frame_wants());
        if (next)
            vsync.ask();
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
        dil::phase_steps_use(g_frame_log.on ? &g_steps : nullptr);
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
        using FL = dil::host::FrameLog;
        g_frame_log.built(build_ms, woken ? (was_posted ? FL::Post : FL::Msg) : due ? FL::Due : FL::Asked);

        take(dil::take_frame_wants(), fb_w, fb_h);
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
    // part of what was drawn, so a new one makes the whole frame new. (The
    // sequence is every host's: dil_host_loop.h, FrameDamage.)
    const uint32_t         key  = bg ^ (gap_rgb * 0x9E3779B1u) ^ ((uint32_t)gap_px << 20);
    dil::host::FrameDamage dmg;
    const double           dmg0 = NowMs();
    dmg.begin(damage, fast, dil::draw_list(), fb_w, fb_h, key);
    g_frame_log.damage(NowMs() - dmg0);
    if (dmg.unchanged())
    {
        // The screen already shows this frame: nothing to draw, nothing to
        // swap -- and it is on screen, for whoever waits to hear so (dil.h,
        // "Frames on screen").
        dmg.skipped(damage);
        dil::note_frame_shown();
        g_frame_log.skipped();
        g_frame_log.tick(NowMs(), &g_steps);
        g_props.tick(*this, NowMs());
        hint.rest(NowMs());
        // Nothing swapped to wait on: the next frame waits for the vsync
        // asked for above (or as long as a shown one would have stayed up,
        // when none comes).
        release();
        if (next)
            hold(now + period() * frame_every());
        pace_trace.frame("dilapp", now, dt, waited_vsync, "skipped", 0.0, next, held());
        return;
    }
    release();
    // Asking a buffer's age takes the buffer, and waits for one when the
    // display has not given one back yet: time that is not the frame's work
    // (PerfHint), taken out of it below.
    EGLint age = 0;
    const double age0 = NowMs();
    if (egl_damage.age && g_props.partial)
        eglQuerySurface(display, surface, EGL_BUFFER_AGE_EXT, &age);
    const double waited_ms = NowMs() - age0;
    dmg.age(damage, age);
    const bool           all  = dmg.all;
    const dil::ClipRect& need = dmg.need;
    // GL's rows count from the bottom (dil_egl_damage.h).
    auto gl_rect = [&](const dil::ClipRect& r, EGLint* out) {
        int q[4];
        dil::egl_damage::rect(r, fb_h, q);
        for (int i = 0; i < 4; ++i)
            out[i] = (EGLint)q[i];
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

    // Only the damage is drawn when the buffer kept the rest; cleared above,
    // by this host (the band is another colour), so the backend clears nothing.
    dmg.draw_begin(nullptr);
    const double gpu0 = NowMs();
    {
        DIL_TRACE("gpu submit");
        dil::gpu::render(dil::draw_list(), fb_w, fb_h);
    }
    dmg.draw_end();
    const double swap0 = NowMs();
    EGLBoolean shown;
    {
        DIL_TRACE("swap");
        if (!all && egl_damage.swap)
        {
            EGLint r[4];
            gl_rect(dmg.changed, r);
            shown = egl_damage.swap(display, surface, r, 1);
        }
        else
            shown = eglSwapBuffers(display, surface);
    }
    const double swapped = NowMs();

    // The context was lost after all -- the system reclaimed it while it was
    // kept (park_display()), or the GPU was reset: a new one, and everything
    // uploads again into it.
    if (!shown)
    {
        const EGLint why = eglGetError();
        if (why == EGL_CONTEXT_LOST)
        {
            LOGI("the GL context was lost; starting a new one");
            term_display();
            if (app->window)
                init_display();
            return;
        }
        // Not shown for another reason (a window on its way out, a buffer
        // that could not be had): no buffer holds this frame, so nothing is
        // known of any of them, and the next frame is a whole one. Tried
        // again at once the first time, then a tenth of a second apart and
        // from then on a second (PresentRetry) -- never back to back, and
        // never given up on: three tries at once and then nothing left a
        // window that took its first frame a moment late blank until
        // something else woke the loop.
        damage.reset();
        const bool   first = swap_retry.fails == 0;
        const double wait  = swap_retry.failed();
        if (first || swap_retry.fails == 5)
            LOGE("the frame was not shown (EGL error 0x%x)", why);
        // A whole build at that time (a time that has come is a frame due: FrameSchedule).
        next      = false;
        fast_next = false;
        if (swapped / 1000.0 + wait < at)
            at = swapped / 1000.0 + wait;
        hint.rest(swapped);
        pace_trace.frame("dilapp", now, dt, waited_vsync, "failed", swapped - swap0, next, false);
        return;
    }
    swap_retry.shown();
    // On screen, for whoever waits to hear so (dil.h, "Frames on screen"):
    // said by the host as it swaps, where it used to be taken as shown by the
    // start of the next frame -- which a swap that failed was too, and which
    // left last_frame_ms() at nothing on a phone.
    dil::note_frame_shown();

    // The surface takes a window's new size -- a rotation, a split screen --
    // only as a frame is handed over, and says so only after: this frame was
    // drawn at the old one, and the display stretches it into the new window
    // until the next. NativeActivity reads the same size to decide whether to
    // say the window was resized, so that may never come; and a frame nothing
    // changed in is not drawn. So the next frame is asked for here, a whole
    // one.
    if (app->window)
    {
        const int32_t win_w = ANativeWindow_getWidth(app->window), win_h = ANativeWindow_getHeight(app->window);
        if (win_w <= 0 || win_h <= 0 || (win_w == fb_w && win_h == fb_h))
            chase_tries = 0;
        else
        {
            // A few frames for each size the window takes, not for ever: a
            // surface that keeps a size of its own is left to.
            if (win_w != chase_w || win_h != chase_h)
            {
                chase_w     = win_w;
                chase_h     = win_h;
                chase_tries = 0;
            }
            if (chase_tries < 3)
            {
                ++chase_tries;
                damage.reset();
                dirty = true;
            }
        }
    }

    if (!first_shown)
    {
        first_shown = true;
        LogStartup(swapped, started_ms);
    }
    // What the frame cost this thread: all of it but the wait for a buffer.
    const double work_ms = swapped - now * 1000.0 - waited_ms;
    g_frame_log.shown(build_ms, swap0 - gpu0, swapped - swap0, !all, dmg.share(fb_w, fb_h));
    hint.frame(work_ms, pacer.period(), swapped);
    note_cost(work_ms / 1000.0);
    pace_trace.frame("dilapp", now, dt, waited_vsync, fast ? "fast" : "shown", swapped - swap0, next, false);
    // What moves dil::globals_epoch() shows in a trace: while it stands still, components
    // at rest and hidden ones skip their polls (dil.h).
    if (dil::trace::enabled())
        dil::trace::counter("dil globals epoch", (long long)dil::globals_epoch());
    g_frame_log.tick(swapped, &g_steps);
    g_props.tick(*this, swapped);
    pace_trace.on = g_props.pace;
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

// What arrived off the frame thread, with no window to draw a frame into --
// the app is off screen, behind the home screen or another app, and may well
// go on working there (a player, a download, a link kept open by a foreground
// service). The loop draws nothing then, and used to run nothing either: a
// dil::net response, a dil::post from a worker or a dil::after timer waited
// for the app to come back to the front, unless a dil::work task happened to
// be pumping them. As the Windows host does for a minimised window, the frame
// tasks run when something wakes the loop or a time they asked for comes, and
// the loop sleeps until the next of those. No screen is built: what a .dil
// shows is worked out when there is a window again.
void AppLoop::idle_frame()
{
    posted = false;
    // (dil_host_loop.h: a task asking for "the next frame" is looked at again a period later, not at once.)
    dil::host::idle_frame(*this, NowSeconds(), period());
}

// How long the loop may sleep: not at all when a frame is due, until the time
// the last frame asked to be woken at, or until something happens
// (FrameSchedule's, by this host's clock). Before the first frame there is
// nothing to do without a window; after it, the frame tasks (idle_frame()).
int AppLoop::sleep_ms() const
{
    if (!ready && !first_shown)
        return -1;
    return FrameSchedule::sleep_ms(NowSeconds());
}

uint32_t AppLoop::frame_every() const { return g_props.divisor ? (uint32_t)divisor.divisor() : 1u; }

// A frame took `seconds` of this thread to make. Of a run of frames (an
// animation, a drag): the divisor is judged again -- a frame on its own, after
// a quiet spell, says nothing about whether frames can keep up.
void AppLoop::note_cost(double seconds)
{
    if (!g_props.divisor || !g_props.pace_vsync)
        return;
    // (A frame started at its vsync that took all but the whole period is still shown at the
    // next one -- measured: 15 ms of cost on a 16.7 ms display, every vsync made -- so only
    // frames past a period take the next divisor: FrameDivisor::frame()'s `fits_part` is 1.)
    dil::host::note_frame_cost(divisor, in_run, refresh, seconds, 1.0, "dilapp");
}

// Whether the frame that is due waits for a vsync still: see `used_vsync`.
// With a divisor, for one that many periods after the last frame's (half a
// period short of it, for the clock's jitter).
bool AppLoop::wait_vsync()
{
    if (!g_props.pace_vsync)
        return false;
    const uint32_t k = frame_every();
    if (vsync.heard != used_vsync && (k <= 1 || vsync.last - used_vsync_time >= ((double)k - 0.5) * period()))
        return false;
    const double now = NowSeconds();
    if (wait_since <= 0.0)
        wait_since = now;
    return now < wait_limit() && vsync.ask();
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

    // An instance a newer activity has replaced answers for nothing but its own window going:
    // the renderer, the insets, the configuration and the lifecycle a screen reads are the
    // process's, and the newer instance's now. Its task brought back to the front (two tasks
    // of one app, switched between) used to do all of it again from here --
    //   - a window: a context of this thread's and DIL's renderer started in it, so the newer
    //     instance's textures and shaders were another context's and its screen went blank;
    //   - a resize: the insets asked of the newer activity's window from this thread, under
    //     the lock both instances take, which never came back while the main thread waited
    //     for the newer instance to let its own window go -- and that one waited for the
    //     lock. Both tasks black, and the app not responding.
    // Its own window stays empty: it draws nothing, and waits to be destroyed.
    if (g_current_app.load() != loop->owner)
    {
        if (cmd == APP_CMD_TERM_WINDOW)
            loop->park_display();   // (what it still holds of its own, let go: term_display())
        return;
    }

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
        // (The loop goes on running the frame tasks without a window --
        // idle_frame() -- so it still says it pumps them: a dil::work runner
        // does not pump them as well.)
        loop->park_display();   // the context stays for the next window
        break;

    // The window or the part of it the activity may use moved: rotation, a
    // split screen, the cutout. Ask for the insets now rather than a few
    // frames from now, since there may not be a few frames.
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONTENT_RECT_CHANGED:
        dil::android::refresh_insets();
        loop->damage.reset();   // drawn whole, and so shown: see draw_frame(), after the swap
        break;

    // The system wants the window drawn again -- it was resized, or what it
    // held is gone. A frame nothing changed in would not be drawn, so the
    // next is a whole one.
    case APP_CMD_WINDOW_REDRAW_NEEDED:
        loop->damage.reset();
        break;

    // Rotation, dark mode, the font-size and display-size settings: the
    // manifest's configChanges keeps the activity alive through them, and DIL
    // re-lays out in the next frame instead.
    case APP_CMD_CONFIG_CHANGED:
        dil::android::config_changed();
        dil::android::refresh_insets();
        loop->damage.reset();   // a rotation: as for a resize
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

    // The schedule's count of vsyncs is the choreographer's; and this host
    // says when a frame is on screen (draw_frame(), as it swaps).
    loop.vsync.beat = &loop.beat;
    dil::host_notes_frames_shown();

    app_->userData             = &loop;
    app_->onAppCmd             = OnAppCmd;
    app_->onInputEvent         = OnInputEvent;
    app_->inputPollSource.process = ProcessInput;
    app_->cmdPollSource.process   = ProcessCmd;

    // The renderer and the fonts, while Android is still making the window (prepare_display()).
    {
        std::lock_guard<std::mutex> hold(g_dil_lock);
        if (g_current_app.load() == this)
            loop.prepare_display();
    }

    for (;;)
    {
        // Sleep until something happens or the screen's next change is due;
        // then take everything that is waiting before drawing.
        int timeout = loop.sleep_ms();
        // A frame is due: it starts at the next vsync, whose callback ends
        // the sleep (wait_vsync()).
        if (timeout == 0 && loop.ready && loop.wait_vsync())
        {
            const double ms = (loop.wait_limit() - NowSeconds()) * 1000.0;
            timeout = ms > 1.0 ? (int)ceil(ms) : 1;
        }
        // Kept on the bigger cores for a while after a heavy frame: the sleep
        // ends when that does, so a thread gone idle is let go (PerfHint).
        if (const double kept = loop.hint.kept_until(); kept > 0.0)
        {
            const double ms = kept - NowMs();
            const int    k  = ms > 1.0 ? (int)ceil(ms) + 1 : 1;
            if (timeout < 0 || timeout > k)
                timeout = k;
        }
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
                {
                    dil::android::detach();
                    dil::set_host_pumping(false);   // no loop runs the frame tasks any more
                }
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
            loop.dirty = loop.posted = true;
        // Replaced by a newer activity in this process: it draws nothing more
        // -- the renderer, the pictures and the input are the new screen's --
        // and only waits for Android to destroy it.
        if (g_current_app.load() != this)
            continue;
        loop.hint.rest(NowMs());
        if (!loop.ready)
        {
            // No window: the frame tasks alone (idle_frame()), once the app
            // has shown a frame.
            if (loop.first_shown && loop.due(NowSeconds()))
            {
                std::lock_guard<std::mutex> hold(g_dil_lock);
                if (g_current_app.load() == this)
                    loop.idle_frame();
            }
            continue;
        }
        {
            // What a command or an input event's handler asked for outside a
            // frame (FrameSchedule::asked_between_frames), as the Windows
            // host looks after its messages.
            std::lock_guard<std::mutex> hold(g_dil_lock);
            if (g_current_app.load() == this)
                loop.asked_between_frames(NowSeconds());
        }
        if (loop.frame_due() && !loop.wait_vsync())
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
