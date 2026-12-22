// dil::notify on Linux (D92 stage 4): org.freedesktop.Notifications, on a
// session-bus connection of its own and a thread that answers it, as the tray does.
//
// - show(): Notify, its "default" action the tap. A tap or a button is heard as
//   ActionInvoked while this process runs; one left on screen by a process that
//   ended goes nowhere (the specification has no way back to a program that is gone).
// - schedule(): a record in <files>/dil_notify/<id>.txt and a systemd user timer
//   (dil_user_timers) that starts the program with --dil-notify-due <id>. That
//   launch hands it to the instance running, which shows it; with none, it is the
//   app, its window hidden, showing the notification and staying for its tap,
//   quitting when it is closed.
//
// rdil: rdil-notify's linux.rs.

#include "dil/notify/dil_notify_backend.h"
#include "dil/notify/dil_notify_linux.h"

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_app_window.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_signal.h"
#include "dil/support/dil_dbus.h"
#include "dil/support/linux/dil_user_timers.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <map>
#include <mutex>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>

#define LOGE(...) ::dil::log_error("dil.notify", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.notify", __VA_ARGS__)

namespace dil {
namespace notify {
namespace linux_notify {
namespace {

const char* const kNotifications = "org.freedesktop.Notifications";
const char* const kNotificationsPath = "/org/freedesktop/Notifications";
const char* const kInstancePath = "/org/dil/Instance";
const char* const kInstance = "org.dil.Instance";

std::string app_id()
{
    const std::string id = dil::platform::app_id();
    return id.empty() ? std::string("app") : id;
}

struct Ask
{
    enum Kind { Show, Close, CloseAll } kind = Show;
    Out         out;
    const char* close_kind = "";
    int         id = 0;
};

struct Shown
{
    uint32_t    server_id = 0;
    std::string kind;
    std::string payload;
};

// Everything the thread owns but `asks`, which the frame thread fills.
struct Link
{
    dbus::Connection bus;
    int              wake = -1;
    bool             server = false;
    std::mutex       lock;
    std::vector<Ask> asks;
    // by (kind, our id): an alarm and a notification may share a number
    std::map<std::pair<std::string, int>, Shown> shown;
};

std::atomic<Link*> g_link{ nullptr };
std::once_flag     g_once;

void (*g_act_hook)(int, const std::string&, const std::string&) = nullptr;
void (*g_fire_hook)(int) = nullptr;
std::vector<int> g_staying;   // frame thread: the ids a launch for a scheduled one stays for

void show_due(int id);
void closed(int id);

// ---- the thread ----

const std::pair<const std::pair<std::string, int>, Shown>* ours(Link& l, uint32_t server_id)
{
    if (!server_id)
        return nullptr;
    for (const auto& s : l.shown)
        if (s.second.server_id == server_id)
            return &s;
    return nullptr;
}

void asked(Link& l, Ask& a)
{
    auto close_one = [&l](uint32_t server_id) {
        dbus::Message m = dbus::Message::method_call(kNotifications, kNotificationsPath, kNotifications,
                                                     "CloseNotification", { dbus::Value::Uint32(server_id) });
        m.flags = dbus::kNoReplyExpected;
        l.bus.send(m);
    };
    if (a.kind == Ask::Show)
    {
        const Out&                      o = a.out;
        const std::pair<std::string, int> key(o.kind, o.id);
        auto                            had = l.shown.find(key);
        const uint32_t                  replaces = had == l.shown.end() ? 0 : had->second.server_id;
        std::vector<std::string>        actions = { "default", "Open" };
        for (const auto& x : o.actions)
        {
            actions.push_back(x.first);
            actions.push_back(x.second);
        }
        dbus::Value hints = dbus::Value::Dict();
        hints.dict_set("urgency", dbus::Value::Byte((uint8_t)(o.urgency < 0 ? 0 : o.urgency > 2 ? 2 : o.urgency)));
        hints.dict_set("desktop-entry", dbus::Value::String(app_id()));
        if (o.silent)
            hints.dict_set("suppress-sound", dbus::Value::Bool(true));
        if (o.resident)
            hints.dict_set("resident", dbus::Value::Bool(true));
        if (o.value >= 0)
            hints.dict_set("value", dbus::Value::Int32(o.value > 100 ? 100 : o.value));
        const int32_t timeout = o.resident || o.urgency >= 2 ? 0 : -1;
        Shown&        s       = l.shown[key];
        s.server_id           = replaces;
        s.kind                = o.kind;
        s.payload             = o.payload;
        l.bus.call_async(dbus::Message::method_call(kNotifications, kNotificationsPath, kNotifications, "Notify",
                                                    { dbus::Value::String(app_id()), dbus::Value::Uint32(replaces),
                                                      dbus::Value::String(app_id()), dbus::Value::String(o.title),
                                                      dbus::Value::String(o.body), dbus::Value::StringArray(actions),
                                                      hints, dbus::Value::Int32(timeout) }),
                         [&l, key](const dbus::Message& r) {
                             auto it = l.shown.find(key);
                             if (it != l.shown.end() && !r.is_error() && !r.body.empty())
                                 it->second.server_id = (uint32_t)r.body[0].uint();
                         });
    }
    else if (a.kind == Ask::Close)
    {
        auto it = l.shown.find(std::make_pair(std::string(a.close_kind), a.id));
        if (it != l.shown.end())
        {
            if (it->second.server_id)
                close_one(it->second.server_id);
            l.shown.erase(it);
        }
    }
    else
    {
        for (auto& s : l.shown)
            if (s.second.server_id)
                close_one(s.second.server_id);
        l.shown.clear();
    }
}

void run(Link* l)
{
    for (;;)
    {
        if (!l->bus.connected())
            return;
        pollfd fds[2] = { { l->bus.fd(), POLLIN, 0 }, { l->wake, POLLIN, 0 } };
        const int t   = l->bus.next_timeout_ms();
        poll(fds, 2, t);
        uint64_t n;
        if (read(l->wake, &n, sizeof n) < 0)
        {
            // nothing to drain
        }
        std::vector<Ask> asks;
        {
            std::lock_guard<std::mutex> hold(l->lock);
            asks.swap(l->asks);
        }
        for (Ask& a : asks)
            asked(*l, a);
        l->bus.dispatch();
    }
}

void listen(Link& l)
{
    l.bus.add_match(std::string("type='signal',interface='") + kNotifications + "',member='ActionInvoked'",
                    [&l](const dbus::Message& m) {
                        if (m.body.size() < 2)
                            return;
                        const auto* s = ours(l, (uint32_t)m.body[0].uint());
                        if (!s)
                            return;
                        const int         id     = s->first.second;
                        const std::string action = m.body[1].str(), payload = s->second.payload;
                        if (s->second.kind == "alarm" && action != "default")
                            dil::post([id, action, payload] {
                                if (g_act_hook)
                                    g_act_hook(id, action, payload);
                            });
                        else
                            dil::post([id, payload] {
                                LOGI("notification %d tapped", id);
                                dil::app_window::show();
                                Tap t;
                                t.id      = id;
                                t.payload = payload;
                                deliver_tap(t);
                            });
                    });
    l.bus.add_match(std::string("type='signal',interface='") + kNotifications + "',member='NotificationClosed'",
                    [&l](const dbus::Message& m) {
                        if (m.body.empty())
                            return;
                        const auto* s = ours(l, (uint32_t)m.body[0].uint());
                        if (!s)
                            return;
                        const auto key = s->first;
                        l.shown.erase(key);
                        if (key.first.empty())
                            dil::post([id = key.second] { closed(id); });
                    });
    l.bus.export_object(kInstancePath, [](const dbus::Message& c, std::vector<dbus::Value>&, std::string& error_name,
                                          std::string& error_text) {
        const int id = c.body.empty() ? 0 : (int)c.body[0].sint();
        if (c.interface == kInstance && c.member == "Due" && id)
        {
            dil::post([id] { show_due(id); });
            return true;
        }
        if (c.interface == kInstance && c.member == "Fire" && id)
        {
            dil::post([id] {
                if (g_fire_hook)
                    g_fire_hook(id);
            });
            return true;
        }
        error_name = "org.freedesktop.DBus.Error.UnknownMethod";
        error_text = c.member;
        return false;
    });
}

Link* link()
{
    std::call_once(g_once, [] {
        Link*       l = new Link();   // the thread's for the life of the process
        std::string err;
        if (!l->bus.connect_session(err))
        {
            delete l;
            return;
        }
        l->wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        dbus::Message reply;
        l->server = l->bus.call(dbus::Message::method_call(kNotifications, kNotificationsPath, kNotifications,
                                                            "GetServerInformation"),
                                reply, err, 2000) &&
                    !reply.is_error();
        listen(*l);
        if (l->bus.request_name(instance_name(), dbus::kNameDoNotQueue) != dbus::kNamePrimaryOwner)
            LOGI("%s is another's: a launch hands nothing to this one", instance_name().c_str());
        g_link = l;
        std::thread(run, l).detach();
    });
    return g_link.load();
}

bool ask(Ask a)
{
    Link* l = link();
    if (!l)
        return false;
    {
        std::lock_guard<std::mutex> hold(l->lock);
        l->asks.push_back(std::move(a));
    }
    const uint64_t one = 1;
    if (write(l->wake, &one, sizeof one) < 0)
    {
        // full: the thread is awake anyway
    }
    return true;
}

// ---- scheduled ones ----

std::string records_dir() { return dil::platform::files_dir() + "/dil_notify"; }
std::string record_path(int id) { return records_dir() + "/" + std::to_string(id) + ".txt"; }
std::string tag_of(int id) { return "notify " + std::to_string(id); }

std::string line_of(const std::string& s)
{
    std::string out;
    for (char c : s)
    {
        if (c == '\\')
            out += "\\\\";
        else if (c == '\n')
            out += "\\n";
        else
            out += c;
    }
    return out;
}

std::string unline(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '\\' && i + 1 < s.size())
        {
            ++i;
            out += s[i] == 'n' ? '\n' : s[i];
        }
        else
            out += s[i];
    }
    return out;
}

// "title\nbody\npayload\nrepeat_ms\nsilent", each line's newlines escaped.
std::string record_of(const Notification& n, int64_t repeat_ms)
{
    return line_of(n.title) + "\n" + line_of(n.body) + "\n" + line_of(n.payload) + "\n" + std::to_string(repeat_ms) +
           "\n" + (n.silent ? "1" : "0") + "\n";
}

bool notification_of(int id, const std::string& text, Notification& n, int64_t& repeat)
{
    std::vector<std::string> lines;
    size_t                   at = 0;
    while (at <= text.size())
    {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos)
            nl = text.size();
        lines.push_back(text.substr(at, nl - at));
        at = nl + 1;
    }
    if (lines.size() < 4)
        return false;
    n         = Notification();
    n.id      = id;
    n.title   = unline(lines[0]);
    n.body    = unline(lines[1]);
    n.payload = unline(lines[2]);
    repeat    = strtoll(lines[3].c_str(), nullptr, 10);
    n.silent  = lines.size() > 4 && lines[4] == "1";
    return true;
}

bool read_file(const std::string& path, std::string& out)
{
    out.clear();
    FILE* f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char   buf[4096];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, got);
    fclose(f);
    return true;
}

Out out_of(const Notification& n)
{
    Out o;
    o.id      = n.id;
    o.title   = n.title;
    o.body    = n.body;
    o.payload = n.payload;
    if (n.progress >= 0)
        o.value = n.progress * 100 / (n.progress_max > 1 ? n.progress_max : 1);
    o.silent   = n.silent || o.value >= 0 || n.progress == -2;
    o.resident = n.ongoing;
    return o;
}

// A scheduled one came due here: shown, its record let go when it does not repeat.
void show_due(int id)
{
    std::string  text;
    Notification n;
    int64_t      repeat = 0;
    if (!read_file(record_path(id), text) || !notification_of(id, text, n, repeat))
    {
        LOGI("scheduled %d: no record (cancelled meanwhile)", id);
        return;
    }
    show_out(out_of(n));
    if (repeat <= 0)
    {
        unlink(record_path(id).c_str());
        linux_timers::remove(app_id(), tag_of(id));
    }
}

void closed(int id)
{
    bool had = false;
    for (size_t i = 0; i < g_staying.size(); ++i)
        if (g_staying[i] == id)
        {
            g_staying.erase(g_staying.begin() + (long)i);
            had = true;
            break;
        }
    if (had && g_staying.empty() && dil::app_window::start_hidden() && !dil::app_window::shown())
        dil::app_window::quit();
}

int64_t now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int g_next_id = 0x7ff00000;

} // namespace

std::string instance_name()
{
    // a bus name's elements may not start with a digit, nor hold '-'
    const std::string id = app_id();
    std::string       out, e;
    auto              flush = [&] {
        if (e.empty() || (e[0] >= '0' && e[0] <= '9'))
            e = "_" + e;
        out += (out.empty() ? "" : ".") + e;
        e.clear();
    };
    for (char c : id)
    {
        if (c == '.')
            flush();
        else
            e += ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_') ? c : '_';
    }
    flush();
    return out + ".DilInstance";
}

void start() { link(); }

bool available()
{
    Link* l = link();
    return l && l->server;
}

bool show_out(const Out& o)
{
    Ask a;
    a.kind = Ask::Show;
    a.out  = o;
    return ask(std::move(a));
}

void close(int id) { close_kind("", id); }

void close_kind(const char* kind, int id)
{
    if (!g_link.load())
        return;
    Ask a;
    a.kind       = Ask::Close;
    a.close_kind = kind;
    a.id         = id;
    ask(std::move(a));
}

bool hand_to_instance(const char* member, int id)
{
    dbus::Connection bus;
    std::string      err;
    if (!bus.connect_session(err))
        return false;
    dbus::Message reply;
    return bus.call(dbus::Message::method_call(instance_name(), kInstancePath, kInstance, member,
                                               { dbus::Value::Int32(id) }),
                    reply, err, 5000) &&
           !reply.is_error();
}

void set_act_hook(void (*hook)(int, const std::string&, const std::string&)) { g_act_hook = hook; }
void set_fire_hook(void (*hook)(int)) { g_fire_hook = hook; }

bool launch_due(int id)
{
    if (hand_to_instance("Due", id))
        return true;
    start();
    g_staying.push_back(id);
    dil::app_window::set_start_hidden(true);
    show_due(id);
    return false;
}

} // namespace linux_notify

namespace backend {

bool available() { return true; }

void create_channel(const Channel&) {}   // Linux has none

int show(const Notification& n)
{
    const int id = n.id ? n.id : --linux_notify::g_next_id;
    if (!linux_notify::available())
        return 0;
    linux_notify::Out o = linux_notify::out_of(n);
    o.id                = id;
    linux_notify::show_out(o);
    return id;
}

int schedule(const Notification& n, int64_t at_unix_ms, int64_t repeat_ms)
{
    using namespace linux_notify;
    const int id = n.id ? n.id : --g_next_id;
    mkdir(records_dir().c_str(), 0700);
    FILE* f = fopen(record_path(id).c_str(), "wb");
    if (!f)
        return 0;
    const std::string text = record_of(n, repeat_ms > 0 ? repeat_ms : 0);
    const bool        ok   = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    if (!ok)
        return 0;
    linux_timers::Start s;
    s.tag         = tag_of(id);
    s.argv        = { linux_timers::program(), "--dil-notify-due", std::to_string(id) };
    s.at_unix_ms  = at_unix_ms > now_ms() ? at_unix_ms : now_ms();
    s.period_ms   = repeat_ms > 0 ? (repeat_ms < 60000 ? 60000 : repeat_ms) : 0;
    s.persisted   = true;
    s.description = "dil::notify " + std::to_string(id) + " of " + app_id();
    std::string err;
    if (!linux_timers::set(app_id(), s, err))
    {
        LOGE("schedule %d: %s", id, err.c_str());
        unlink(record_path(id).c_str());
        return 0;
    }
    return id;
}

void cancel(int id)
{
    using namespace linux_notify;
    close(id);
    linux_timers::remove(app_id(), tag_of(id));
    unlink(record_path(id).c_str());
}

void cancel_all()
{
    using namespace linux_notify;
    if (g_link.load())
    {
        Ask a;
        a.kind = Ask::CloseAll;
        ask(std::move(a));
    }
    std::vector<int> ids;
    if (DIR* d = opendir(records_dir().c_str()))
    {
        while (dirent* e = readdir(d))
            if (const int id = atoi(e->d_name))
                ids.push_back(id);
        closedir(d);
    }
    for (int id : ids)
        cancel(id);
}

bool permitted() { return linux_notify::available(); }

void request_permission(std::function<void(bool)> done)
{
    if (done)
        done(linux_notify::available());
}

bool can_schedule_exact() { return true; }
void open_exact_alarm_settings() {}

// The instance's name is owned from the start (the host's start()): taps come on
// the connection's thread.
void start_taps() { linux_notify::start(); }

} // namespace backend
} // namespace notify
} // namespace dil
