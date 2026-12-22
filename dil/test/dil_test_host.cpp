// The frame loop's host calls, for a test program that links the parts of DIL
// that make them (dil::after, dil::net, dil::settings, ...) but not the
// runtime that answers them (dil/runtime/dil.cpp): nothing sleeps here, since
// dil::test::pump() turns the loop by itself, so waking and asking for frames
// are no-ops, and the frame-task hooks are kept for pump() to run.
//
// It is in dil_test_base, with dil_log.cpp and dil_after.cpp, which
// dil_add_test() links only into a program without the runtime; one with it
// gets these from dil.cpp. The same stubs an app's and another app's suites
// had in their frame_loop.cpp.

#include "dil/runtime/dil_log.h"

#include <stdint.h>

namespace dil {

namespace {
constexpr int kMaxHooks = 16;   // dil.h's kMaxFrameTaskHooks
void (*g_hook[kMaxHooks])() = {};
int g_hooks = 0;
} // namespace

void wake_host() {}

void add_frame_task_hook(void (*run)())
{
    for (int i = 0; i < g_hooks; ++i)
        if (g_hook[i] == run)
            return;
    if (g_hooks < kMaxHooks)
    {
        g_hook[g_hooks++] = run;
        return;
    }
    log_error("dil", "add_frame_task_hook: more than %d hooks; this one is not installed", kMaxHooks);
}

void run_frame_tasks()
{
    for (int i = 0; i < g_hooks; ++i)
        g_hook[i]();
}

// dil::after asks for a frame at its deadline; this host pumps constantly.
void want_frame_in(double) {}
void want_frame_at(double) {}
void want_next_frame() {}

// No frame clock: nothing here says a frame began, so an animation's delay
// counts the dt it is stepped by (Anim::step), as a Timer does with serial 0.
uint64_t frame_serial() { return 0; }
double   frame_time() { return 0.0; }

// Frames on screen (dil.h): no screen, so nothing is ever waiting to be shown.
uint64_t build_serial() { return 0; }
uint64_t shown_build_serial() { return 0; }
double   last_frame_ms() { return 0.0; }
void     note_frame_shown() {}
void     host_notes_frames_shown() {}
void     add_frame_shown_hook(void (*)()) {}

// dil::post() hands the frame loop its drain; pump() drains by itself.
void set_post_drain(void (*)()) {}

} // namespace dil
