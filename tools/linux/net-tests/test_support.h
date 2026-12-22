// What the Linux net suites share: the two calls a host makes for dil::net (a wake-up and a frame loop), a
// reachability answer for "the app is on screen", and run() -- one request, delivered on this thread the way a
// screen gets it. Included once per executable.
#pragma once

#include "dil/net/dil_net.h"
#include "dil/runtime/dil_screen.h"

#include "dil/test/dil_test.h"

#include <stdlib.h>
#include <stdio.h>

#include <chrono>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

namespace dil {

static void (*g_hook[16])() = {};
static int g_hooks          = 0;

void wake_host() {}

void add_frame_task_hook(void (*run)())
{
    if (g_hooks < 16)
        g_hook[g_hooks] = run;
    ++g_hooks;
}

void run_frame_tasks()
{
    for (int i = 0; i < g_hooks && i < 16; ++i)
        if (g_hook[i])
            g_hook[i]();
}

// Reachability asks the runtime whether the app is on screen. This test is the app, and it is looking.
namespace app {
State state() { return State::Active; }
} // namespace app

} // namespace dil

namespace nt {

inline std::string env(const char* name)
{
    const char* v = getenv(name);
    return v ? std::string(v) : std::string();
}

inline std::string slurp(const std::string& path)
{
    std::ifstream     f(path);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

inline bool has(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

inline int count_lines_with(const std::string& text, const std::string& needle)
{
    int    n  = 0;
    size_t at = 0;
    while ((at = text.find(needle, at)) != std::string::npos)
    {
        ++n;
        at += needle.size();
    }
    return n;
}

// Pumps the frame thread until `done` says so or the time runs out.
template <class F>
bool until(F done, int ms = 5000)
{
    for (int i = 0; i < ms / 2; ++i)
    {
        dil::run_frame_tasks();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    dil::run_frame_tasks();
    return done();
}

// One request, the way a screen sends it: on the pool, delivered on this thread. `handle` (if given) is the
// running request, so a progress handler can cancel what it watches.
inline dil::net::Handle g_running;

inline dil::net::Response run(dil::net::Request r, int timeout_ms = 60000)
{
    dil::net::Response out;
    bool               done = false;
    g_running               = dil::net::send(r, [&](const dil::net::Response& resp) {
        out  = resp;
        done = true;
    });
    if (!until([&] { return done; }, timeout_ms))
        out.message = "the request never came back at all";
    g_running = dil::net::Handle();
    return out;
}

} // namespace nt
