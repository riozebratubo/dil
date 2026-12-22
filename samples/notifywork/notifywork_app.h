#pragma once

// What notifywork.dil's `native { }` blocks reach for, and what tasks.cpp and
// main.cpp share: the probe's whole C++ side.
//
// A task may run in a process with no screen at all -- the system started it
// for the job -- so everything writes to one log file under files_dir()
// (log()), and the screen shows the file's tail, re-read every second. That
// is how a job that ran with the app closed shows up when it is opened again.

#include "dil/notify/dil_notify.h"
#include "dil/platform/dil_platform.h"
#include "dil/push/dil_push.h"
#include "dil/runtime/dil_after.h"
#include "dil/work/dil_work.h"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

namespace app {

struct State
{
    std::string log;             // the log file's tail, for the screen
    std::string token;           // FCM's, once it arrives
    int64_t     download = 0;    // the last download started
    dil::TimerHandle refresh;
};

extern State state;

inline std::string log_path()
{
    const std::string dir = dil::platform::files_dir();
#ifdef _WIN32
    return dir + "\\notifywork.log";
#else
    return dir + "/notifywork.log";
#endif
}

// One line, stamped with the wall clock and which process wrote it.
inline void log(const char* who, const std::string& text)
{
    char stamp[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(stamp, sizeof stamp, "%H:%M:%S", std::localtime(&now));
    if (FILE* f = std::fopen(log_path().c_str(), "ab"))
    {
        std::fprintf(f, "%s %s  %s\n", stamp, who, text.c_str());
        std::fclose(f);
    }
}

// The last ~40 lines, newest first.
inline std::string tail()
{
    std::string all;
    if (FILE* f = std::fopen(log_path().c_str(), "rb"))
    {
        char   buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
            all.append(buf, n);
        std::fclose(f);
    }
    std::vector<std::string> lines;
    size_t at = 0;
    while (at < all.size())
    {
        size_t nl = all.find('\n', at);
        if (nl == std::string::npos)
            nl = all.size();
        if (nl > at)
            lines.push_back(all.substr(at, nl - at));
        at = nl + 1;
    }
    std::string out;
    for (size_t i = lines.size(), n = 0; i > 0 && n < 40; --i, ++n)
        out += lines[i - 1] + "\n";
    return out;
}

inline int64_t now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch()).count();
}

inline const char* state_name(dil::work::DownloadState s)
{
    switch (s)
    {
    case dil::work::DownloadState::Queued:  return "queued";
    case dil::work::DownloadState::Running: return "running";
    case dil::work::DownloadState::Paused:  return "paused";
    case dil::work::DownloadState::Done:    return "done";
    case dil::work::DownloadState::Failed:  return "failed";
    default:                                return "unknown";
    }
}

//-----------------------------------------------------------------------------
// What the buttons do
//-----------------------------------------------------------------------------

template <class Screen>
void refresh(Screen& s)
{
    state.log = tail();
    s.set_logText(state.log);
    s.set_permitted(dil::notify::permitted());
    s.set_exact(dil::notify::can_schedule_exact());
    s.set_pingScheduled(dil::work::scheduled("ping-every"));
    s.set_token(state.token);
    if (state.download)
    {
        const dil::work::DownloadStatus d = dil::work::download_status(state.download);
        char line[160];
        std::snprintf(line, sizeof line, "#%lld %s  %lld / %lld", (long long)d.id, state_name(d.state),
                      (long long)d.received, (long long)d.total);
        s.set_downloadLine(line);
    }
}

template <class Screen>
void init(Screen& s)
{
    dil::notify::create_channel({ "default", "Probe", "Everything the probe posts", dil::notify::Importance::Default });
    dil::notify::create_channel({ "downloads", "Downloads", "Progress of the probe's downloads",
                                  dil::notify::Importance::Low });
    Screen* screen = &s;
    state.refresh  = dil::every(1000, [screen] { refresh(*screen); });
    refresh(s);
}

template <class Screen>
void ask_permission(Screen& s)
{
    Screen* screen = &s;
    dil::notify::request_permission([screen](bool granted) {
        log("ui ", granted ? "notifications: granted" : "notifications: refused");
        refresh(*screen);
    });
}

inline void notify_now()
{
    dil::notify::Notification n;
    n.title   = "Hello from DIL";
    n.body    = "Posted at once. Tap it: the payload comes back to the screen.";
    n.payload = "now:" + std::to_string(now_ms());
    const int id = dil::notify::show(n);
    log("ui ", "shown #" + std::to_string(id));
}

inline void notify_in(int seconds, bool repeat)
{
    dil::notify::Notification n;
    n.title   = repeat ? "Every minute" : "Scheduled";
    n.body    = "Set " + std::to_string(seconds) + " s ago -- close the app first to see it arrive anyway.";
    n.payload = "scheduled:" + std::to_string(seconds);
    const int id = dil::notify::schedule(n, now_ms() + seconds * 1000LL, repeat ? 60000 : 0);
    log("ui ", "scheduled #" + std::to_string(id) + " in " + std::to_string(seconds) + " s" + (repeat ? ", every minute" : ""));
}

inline void progress_demo()
{
    // Five updates of one notification, a second apart, the same id each time.
    static int step = 0;
    step            = 0;
    static dil::TimerHandle t;
    t = dil::every(1000, [] {
        dil::notify::Notification n;
        n.id           = 4242;
        n.channel      = "downloads";
        n.title        = "Working";
        n.progress     = step * 25;
        n.progress_max = 100;
        n.ongoing      = step < 4;
        n.silent       = true;
        n.body         = step < 4 ? std::to_string(step * 25) + "%" : "Done";
        dil::notify::show(n);
        if (++step > 4)
            t.cancel();
    });
}

inline void schedule_ping(bool periodic)
{
    dil::work::Request r;
    r.task    = "ping";
    r.data    = periodic ? "every 15 min" : "once, in 30 s";
    r.network = true;
    if (periodic)
    {
        r.tag       = "ping-every";
        r.period_ms = 15 * 60 * 1000;
    }
    else
    {
        r.tag      = "ping-once";
        r.delay_ms = 30000;
    }
    log("ui ", std::string("schedule ping (") + r.data + "): " + (dil::work::schedule(r) ? "ok" : "refused"));
}

inline void cancel_ping()
{
    dil::work::cancel("ping-every");
    dil::work::cancel("ping-once");
    log("ui ", "ping cancelled");
}

inline void run_ping_here()
{
    log("ui ", "running ping in this process...");
    const dil::work::Result r = dil::work::run("ping", "in-process");
    log("ui ", "ping in-process: " + std::to_string((int)r));
}

inline void start_download(bool system)
{
    const std::string url = "https://speed.cloudflare.com/__down?bytes=20971520";   // 20 MB
    if (system)
    {
        dil::work::SystemDownload d;
        d.url          = url;
        d.path         = "probe-system.bin";
        d.title        = "Probe download (system)";
        d.on_done_task = "download-done";
        state.download = dil::work::system_download(d);
    }
    else
    {
        dil::work::Download d;
        d.url          = url;
        d.path         = "probe-app.bin";
        d.title        = "Probe download (dil::net)";
        d.on_done_task = "download-done";
        state.download = dil::work::download(d);
    }
    log("ui ", std::string(system ? "system" : "app") + " download #" + std::to_string(state.download));
}

inline void cancel_download()
{
    if (state.download)
        dil::work::cancel_download(state.download);
    log("ui ", "download cancelled");
}

inline void clear_log()
{
    if (FILE* f = std::fopen(log_path().c_str(), "wb"))
        std::fclose(f);
}

} // namespace app
