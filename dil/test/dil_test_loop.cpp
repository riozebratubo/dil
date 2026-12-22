// dil::test::pump/wait/wait_until -- see dil_test_loop.h. Generalised from
// An app's tests/support/frame_loop.cpp.

#include "dil/test/dil_test_loop.h"

#include "dil/runtime/dil_after.h"

#include <chrono>
#include <thread>

namespace dil {

// dil.h's, declared here rather than including all of it: the runtime's own
// (dil.cpp) in a program that links it, dil_test_host.cpp's otherwise.
void run_frame_tasks();

namespace test {

void pump()
{
    dil::run_posted();
    dil::run_frame_tasks();
    dil::run_due_timers();
    dil::run_posted();
}

void wait(int ms)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    do
    {
        pump();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < until);
}

namespace {
FramePump g_pump      = nullptr;
void*     g_pump_user = nullptr;
} // namespace

void set_frame_pump(FramePump pump, void* user)
{
    g_pump      = pump;
    g_pump_user = user;
}

bool wait_until(const std::function<bool()>& done, int timeout_ms)
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    if (g_pump)
    {
        if (done())
            return true;
        double start = 0.0;
        g_pump(g_pump_user, &start);   // the frame's own pump() runs the frame tasks too
        double now = start;
        for (;;)
        {
            pump();
            if (done())
                return true;
            const bool virtual_over = now - start >= (double)timeout_ms / 1000.0;
            if (virtual_over && std::chrono::steady_clock::now() >= until)
                return false;
            // Past the virtual deadline only real time is left to wait for (a
            // thread's answer): stop spinning frames as fast as they build.
            if (virtual_over)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            g_pump(g_pump_user, &now);
        }
    }
    for (;;)
    {
        pump();
        if (done())
            return true;
        if (std::chrono::steady_clock::now() >= until)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

} // namespace test
} // namespace dil
