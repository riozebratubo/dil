// The probe's background tasks (dil::work). Each may run with no screen, in a
// process the system started for it, so each only logs to the file and posts
// a notification.

#include "notifywork_app.h"

#include "dil/net/dil_net.h"

namespace {

// A network round trip, synchronous: the task runs on a thread of its own, so
// it may block. Retry when there is no answer, so the system tries again.
dil::work::Result ping(dil::work::Task& t)
{
    const dil::net::Response r =
        dil::net::send(dil::net::Request(dil::net::Method::Get, "https://httpbin.org/get").timeout(15000, 15000));
    app::log("job", "ping (" + t.data() + "): " + (r.ok() ? "HTTP " + std::to_string(r.status)
                                                          : "failed: " + r.message));
    if (!r.ok())
        return dil::work::Result::Retry;

    dil::notify::Notification n;
    n.title   = "Ping";
    n.body    = "httpbin answered " + std::to_string(r.status) + " in " + std::to_string((int)r.elapsed_ms) + " ms (" +
              t.data() + ")";
    n.payload = "ping";
    n.silent  = true;
    dil::notify::show(n);
    return dil::work::Result::Success;
}

// The downloads' on-done task: "<id>\n<done|failed>\n<path>".
dil::work::Result download_done(dil::work::Task& t)
{
    std::string d = t.data();
    for (char& c : d)
        if (c == '\n')
            c = ' ';
    app::log("job", "download-done: " + d);
    dil::notify::Notification n;
    n.title   = "Download finished";
    n.body    = d;
    n.payload = "download";
    dil::notify::show(n);
    return dil::work::Result::Success;
}

// What a push message's "dil_task": "push-task" runs.
dil::work::Result push_task(dil::work::Task& t)
{
    app::log("job", "push-task: " + t.data());
    return dil::work::Result::Success;
}

} // namespace

DIL_TASK("ping", &ping);
DIL_TASK("download-done", &download_done);
DIL_TASK("push-task", &push_task);
