// dil::platform's Linux services over D-Bus: see dil_platform_linux.h.

#include "dil/platform/dil_platform_linux.h"

#include "dil/platform/dil_platform.h"
#if DIL_INBOUND
#include "dil/platform/dil_inbound.h"
#endif
#if DIL_CAMERA
#include "dil/platform/dil_camera_v4l2.h"
#include "dil/runtime/dil_encode.h"
#endif
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_screen.h"
#include "dil/support/dil_secret.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

extern char** environ;

namespace dil {
namespace platform {
namespace linuxsvc {

using dbus::Connection;
using dbus::Message;
using dbus::Value;

namespace {

const char* const kPortalName = "org.freedesktop.portal.Desktop";
const char* const kPortalPath = "/org/freedesktop/portal/desktop";

Services* g_installed = nullptr;

std::string basename_of(const std::string& p)
{
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}

bool copy_file(const std::string& from, const std::string& to)
{
    // Onto itself is done already: opening it to write would empty it first.
    struct stat a, b;
    if (::stat(from.c_str(), &a) == 0 && ::stat(to.c_str(), &b) == 0 && a.st_dev == b.st_dev && a.st_ino == b.st_ino)
        return true;
    std::ifstream in(from, std::ios::binary);
    if (!in)
        return false;
    std::ofstream out(to, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << in.rdbuf();
    return (bool)out;
}

int hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

unsigned pack(double r, double g, double b)
{
    auto c = [](double v) { return (unsigned)(v <= 0 ? 0 : v >= 1 ? 255 : v * 255.0 + 0.5); };
    return 0xFF000000u | c(r) | (c(g) << 8) | (c(b) << 16);
}

unsigned mix(unsigned c, unsigned to_rgb, double t)   // c, 0xAABBGGRR; to: 0 or 255 per channel
{
    auto ch = [&](int shift) {
        const double a = (double)((c >> shift) & 0xFF);
        return (unsigned)(a + ((double)to_rgb - a) * t + 0.5);
    };
    return 0xFF000000u | ch(0) | (ch(8) << 8) | (ch(16) << 16);
}

std::string random_hex(int bytes)
{
    unsigned char buf[32] = {};
    if (bytes > 32) bytes = 32;
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    ssize_t n = fd >= 0 ? read(fd, buf, (size_t)bytes) : -1;
    if (fd >= 0) close(fd);
    if (n != bytes)
        for (int i = 0; i < bytes; ++i)
            buf[i] = (unsigned char)(rand() ^ (int)time(nullptr));
    static const char* const d = "0123456789abcdef";
    std::string s;
    for (int i = 0; i < bytes; ++i) { s += d[buf[i] >> 4]; s += d[buf[i] & 15]; }
    return s;
}

// The portals' filter list: a(sa(us)).
Value filters_value(const std::vector<FileFilter>& filters)
{
    Value arr = Value::Array("(sa(us))");
    for (const FileFilter& f : filters)
    {
        Value pats = Value::Array("(us)");
        for (const std::string& p : f.patterns)
            pats.items.push_back(Value::Struct({ Value::Uint32(0), Value::String(p) }));
        if (pats.items.empty())
            pats.items.push_back(Value::Struct({ Value::Uint32(0), Value::String("*") }));
        arr.items.push_back(Value::Struct({ Value::String(f.label.empty() ? f.patterns.empty() ? "All files" : f.patterns[0] : f.label), pats }));
    }
    return arr;
}

} // namespace

//-----------------------------------------------------------------------------
// Pure helpers
//-----------------------------------------------------------------------------

void accent_shades(unsigned accent, unsigned out[7])
{
    if (!accent)
    {
        for (int i = 0; i < 7; ++i)
            out[i] = 0;
        return;
    }
    out[0] = mix(accent, 255, 0.80);
    out[1] = mix(accent, 255, 0.60);
    out[2] = mix(accent, 255, 0.30);
    out[3] = accent | 0xFF000000u;
    out[4] = mix(accent, 0, 0.20);
    out[5] = mix(accent, 0, 0.40);
    out[6] = mix(accent, 0, 0.60);
}

std::vector<std::string> locations_from_user_dirs(const std::string& text, const std::string& home, int kind)
{
    const char* key = nullptr;
    switch (kind)
    {
    case 0:  key = "XDG_DESKTOP_DIR"; break;
    case 1:  key = "XDG_DOCUMENTS_DIR"; break;
    case 4:  key = "XDG_MUSIC_DIR"; break;
    case 5:  key = "XDG_VIDEOS_DIR"; break;
    case 6:  key = "XDG_PICTURES_DIR"; break;
    case 14: key = "XDG_DOWNLOAD_DIR"; break;
    default: return {};
    }
    std::istringstream in(text);
    std::string        line;
    std::string        found;
    while (std::getline(in, line))
    {
        size_t i = 0;
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t'))
            ++i;
        if (line.compare(i, strlen(key), key) != 0)
            continue;
        i += strlen(key);
        while (i < line.size() && line[i] == ' ')
            ++i;
        if (i >= line.size() || line[i] != '=')
            continue;
        ++i;
        while (i < line.size() && line[i] == ' ')
            ++i;
        std::string v;
        if (i < line.size() && line[i] == '"')
        {
            for (++i; i < line.size() && line[i] != '"'; ++i)
            {
                if (line[i] == '\\' && i + 1 < line.size())
                    ++i;
                v += line[i];
            }
        }
        else
            v = line.substr(i);
        found = v;
    }
    if (found.empty())
        return {};
    if (found.compare(0, 5, "$HOME") == 0)
        found = home + found.substr(5);
    if (found.empty() || found[0] != '/')
        return {};
    // xdg-user-dir answers $HOME for a folder the person turned off ("$HOME/"): that is no folder of this kind.
    if (found == home || found == home + "/")
        return {};
    return { found };
}

bool path_from_file_uri(const std::string& uri, std::string& path)
{
    if (uri.compare(0, 7, "file://") != 0)
        return false;
    size_t i = 7;
    // file://host/path: only the local host (empty or "localhost") names a local file.
    if (uri.compare(i, 9, "localhost") == 0)
        i += 9;
    if (i >= uri.size() || uri[i] != '/')
        return false;
    path.clear();
    for (; i < uri.size(); ++i)
    {
        if (uri[i] == '%' && i + 2 < uri.size() + 0 && hex(uri[i + 1]) >= 0 && hex(uri[i + 2]) >= 0)
        {
            path += (char)(hex(uri[i + 1]) * 16 + hex(uri[i + 2]));
            i += 2;
        }
        else if (uri[i] == '?' || uri[i] == '#')
            break;
        else
            path += uri[i];
    }
    return !path.empty();
}

std::string file_uri_from_path(const std::string& path)
{
    static const char* const d = "0123456789ABCDEF";
    std::string out = "file://";
    for (unsigned char c : path)
    {
        if (isalnum(c) || (c && strchr("/-_.~", c)))   // (a NUL would match the list's own terminator)
            out += (char)c;
        else
        {
            out += '%';
            out += d[c >> 4];
            out += d[c & 15];
        }
    }
    return out;
}

//-----------------------------------------------------------------------------
// Implementation
//-----------------------------------------------------------------------------

struct Services::Impl
{
    Connection  bus;
    bool        started = false;
    std::string app_id;
    std::string address;
    std::string parent;
    Theme       theme;
    std::function<void(const Theme&)> theme_cb;
    std::function<void(const std::vector<std::string>&, const std::string&)> open_cb;
    uint32_t    next_token = 1;
    std::vector<uint32_t> dead_matches;   // matches to remove once dispatch() is out of their handler
    std::string inhibit_handle;
    bool        inhibit_wanted = false;
    bool        inhibit_pending = false;
    bool        owns_name = false;

    // The Secret Service client: its own connection and a lock, so a thread other than the frame's may seal.
    std::mutex  smu;
    Connection  sconn;
    bool        sconn_ok = false;
    bool        sautostart = true;
    std::string ssession;
    std::string scollection;

    std::string request_path(const std::string& token) const
    {
        std::string s = bus.unique_name();
        if (!s.empty() && s[0] == ':')
            s.erase(0, 1);
        for (char& c : s)
            if (c == '.')
                c = '_';
        return std::string("/org/freedesktop/portal/desktop/request/") + s + "/" + token;
    }

    using ResponseCb = std::function<void(uint32_t code, const Value& results)>;

    // A portal call that answers on a Request object: the signal is awaited at the path the handle token
    // fixes in advance, so it cannot be missed whatever order the reply and the signal arrive in.
    // False when the call could not be sent (the bus dropped, or a descriptor it does not carry): nothing
    // would ever answer, and the caller says so or falls back (review 2026-11-06b).
    bool portal_request(const char* iface, const char* member, std::vector<Value> args, Value options, ResponseCb cb)
    {
        const std::string token = "dil" + std::to_string(next_token++);
        const std::string path  = request_path(token);
        options.dict_set("handle_token", Value::String(token));
        args.push_back(options);
        auto fired = std::make_shared<bool>(false);
        auto id    = std::make_shared<uint32_t>(0);
        *id = bus.add_match("type='signal',interface='org.freedesktop.portal.Request',member='Response',path='" + path + "'",
                            [this, cb, fired, id](const Message& sig) {
                                if (*fired || sig.body.size() < 2)
                                    return;
                                *fired = true;
                                dead_matches.push_back(*id);
                                cb((uint32_t)sig.body[0].uint(2), sig.body[1]);
                            });
        const uint32_t sent =
            bus.call_async(Message::method_call(kPortalName, kPortalPath, iface, member, std::move(args)),
                           [this, cb, fired, id](const Message& r) {
                               if (r.is_error() && !*fired)
                               {
                                   *fired = true;
                                   dead_matches.push_back(*id);
                                   Value empty = Value::Dict();
                                   empty.dict_set("error", Value::String(r.error_text().empty() ? r.error_name : r.error_text()));
                                   cb(2, empty);
                               }
                           });
        if (sent == 0)
        {
            *fired = true;
            bus.remove_match(*id);
            return false;
        }
        return true;
    }

    void apply_setting(const std::string& ns, const std::string& key, const Value& v0, bool notify)
    {
        const Value& v = v0.unwrap();
        Theme        t = theme;
        if (ns == "org.freedesktop.appearance" && key == "color-scheme")
            t.dark = v.uint() == 1;
        else if (ns == "org.freedesktop.appearance" && key == "contrast")
            t.high_contrast = v.uint() == 1;
        else if (ns == "org.freedesktop.appearance" && key == "accent-color")
        {
            if (v.type == '(' && v.items.size() == 3)
            {
                const double r = v.items[0].real(-1), g = v.items[1].real(-1), b = v.items[2].real(-1);
                if (r >= 0 && r <= 1 && g >= 0 && g <= 1 && b >= 0 && b <= 1)
                    t.accent = pack(r, g, b);
                else
                    t.accent = 0;
                accent_shades(t.accent, t.accent_palette);
            }
        }
        else if (ns == "org.gnome.desktop.interface" && key == "text-scaling-factor")
        {
            const double f = v.real(1.0);
            t.text_scale = f >= 0.5 && f <= 3.0 ? (float)f : 1.0f;
        }
        else if (ns == "org.gnome.desktop.interface" && key == "enable-animations")
            t.reduce_motion = !v.boolean(true);
        else
            return;
        const bool changed = t.dark != theme.dark || t.high_contrast != theme.high_contrast ||
                             t.text_scale != theme.text_scale || t.accent != theme.accent ||
                             t.reduce_motion != theme.reduce_motion;
        theme = t;
        if (changed && notify && theme_cb)
            theme_cb(theme);
    }

    bool read(const std::string& ns, const std::string& key, Value& out)
    {
        Message reply;
        std::string err;
        if (!bus.call(Message::method_call(kPortalName, kPortalPath, "org.freedesktop.portal.Settings", "Read",
                                           { Value::String(ns), Value::String(key) }),
                      reply, err, 2000) ||
            reply.is_error() || reply.body.empty())
            return false;
        out = reply.body[0].unwrap();
        return true;
    }

    // ---- the Secret Service ----
    bool secret_connect()
    {
        if (sconn_ok && sconn.connected())
            return true;
        sconn.close();
        sconn_ok = false;
        std::string err;
        const bool ok = address.empty() ? sconn.connect_session(err) : sconn.connect_address(address, err);
        if (!ok)
            return false;
        Message reply;
        Message open = Message::method_call("org.freedesktop.secrets", "/org/freedesktop/secrets",
                                            "org.freedesktop.Secret.Service", "OpenSession",
                                            { Value::String("plain"), Value::Variant(Value::String("")) });
        if (!sautostart)
            open.flags |= dbus::kNoAutoStart;
        if (!sconn.call(open, reply, err, 5000) ||
            reply.is_error() || reply.body.size() < 2)
            return false;
        ssession = reply.body[1].s;
        // The default collection ("login" on GNOME and KDE).
        if (!sconn.call(Message::method_call("org.freedesktop.secrets", "/org/freedesktop/secrets",
                                             "org.freedesktop.Secret.Service", "ReadAlias", { Value::String("default") }),
                        reply, err, 5000) ||
            reply.is_error() || reply.body.empty() || reply.body[0].s == "/" || reply.body[0].s.empty())
            return false;
        scollection = reply.body[0].s;
        sconn_ok    = true;
        return true;
    }

    // Waits for a prompt object's Completed; false when dismissed or on timeout.
    bool secret_prompt(const std::string& prompt)
    {
        if (prompt.empty() || prompt == "/")
            return true;
        bool done = false, ok = false;
        const uint32_t id = sconn.add_match("type='signal',interface='org.freedesktop.Secret.Prompt',member='Completed',path='" + prompt + "'",
                                            [&](const Message& m) {
                                                done = true;
                                                ok   = !m.body.empty() && !m.body[0].boolean(true);
                                            });
        Message reply;
        std::string err;
        if (!sconn.call(Message::method_call("org.freedesktop.secrets", prompt, "org.freedesktop.Secret.Prompt", "Prompt",
                                             { Value::String("") }),
                        reply, err, 5000) ||
            reply.is_error())
        {
            sconn.remove_match(id);
            return false;
        }
        const time_t until = time(nullptr) + 120;
        while (!done && time(nullptr) < until && sconn.connected())
        {
            pollfd p{ sconn.fd(), POLLIN, 0 };
            poll(&p, 1, 200);
            sconn.dispatch();
        }
        sconn.remove_match(id);
        return done && ok;
    }

    bool secret_unlock(const std::string& object)
    {
        Message reply;
        std::string err;
        Value paths = Value::Array("o");
        paths.items.push_back(Value::Path(object));
        if (!sconn.call(Message::method_call("org.freedesktop.secrets", "/org/freedesktop/secrets",
                                             "org.freedesktop.Secret.Service", "Unlock", { paths }),
                        reply, err, 5000) ||
            reply.is_error() || reply.body.size() < 2)
            return false;
        return secret_prompt(reply.body[1].s);
    }

    // The item paths SearchItems answers for these attributes, unlocked and
    // locked alike.
    std::vector<std::string> secret_items(const Value& attrs)
    {
        std::vector<std::string> out;
        Message     reply;
        std::string err;
        if (!sconn.call(Message::method_call("org.freedesktop.secrets", "/org/freedesktop/secrets",
                                             "org.freedesktop.Secret.Service", "SearchItems", { attrs }),
                        reply, err, 10000) ||
            reply.is_error())
            return out;
        for (size_t k = 0; k < reply.body.size() && k < 2; ++k)
            for (const Value& p : reply.body[k].items)
                if (!p.s.empty() && p.s != "/")
                    out.push_back(p.s);
        return out;
    }

    // A seal replaces what this key_name held: every other item of this app
    // with this key goes, or each re-seal of a changed token would leave one
    // behind in the keyring for good. Called after the new item is in, so a
    // failure here never loses the secret.
    void secret_drop_others(const std::string& key, const std::string& keep_id)
    {
        const std::vector<std::string> keep = secret_items(attributes(key, keep_id));
        if (keep.empty())
            return;   // the new one cannot be told apart: delete nothing
        for (const std::string& item : secret_items(attributes(key, std::string())))
        {
            if (std::find(keep.begin(), keep.end(), item) != keep.end())
                continue;
            Message     reply;
            std::string err;
            if (sconn.call(Message::method_call("org.freedesktop.secrets", item, "org.freedesktop.Secret.Item",
                                                "Delete"),
                           reply, err, 10000) &&
                !reply.is_error() && !reply.body.empty())
                secret_prompt(reply.body[0].s);
        }
    }

    Value attributes(const std::string& key, const std::string& id)
    {
        Value a = Value::Array("{ss}");
        auto add = [&](const char* k, const std::string& v) {
            a.items.push_back(Value::DictEntry(Value::String(k), Value::String(v)));
        };
        add("application", app_id);
        add("key", key);
        if (!id.empty())
            add("id", id);
        return a;
    }
};

//-----------------------------------------------------------------------------
// Services
//-----------------------------------------------------------------------------

Services::Services() : d(new Impl) {}

Services::~Services()
{
    if (g_installed == this)
        g_installed = nullptr;
}

Services* installed() { return g_installed; }

namespace {
std::string g_desktop_id;
} // namespace

void set_desktop_id(const std::string& id) { g_desktop_id = id; }

std::string desktop_id() { return g_desktop_id.empty() ? platform::app_id() : g_desktop_id; }

bool Services::start(const std::string& app_id, std::string& err, const std::string& address)
{
    d->app_id  = app_id;
    d->address = address;
    const bool ok = address.empty() ? d->bus.connect_session(err) : d->bus.connect_address(address, err);
    if (!ok)
        return false;
    d->started = true;

    // Settings: what is there now, then the changes.
    Value v;
    if (d->read("org.freedesktop.appearance", "color-scheme", v))
        d->apply_setting("org.freedesktop.appearance", "color-scheme", v, false);
    if (d->read("org.freedesktop.appearance", "accent-color", v))
        d->apply_setting("org.freedesktop.appearance", "accent-color", v, false);
    if (d->read("org.freedesktop.appearance", "contrast", v))
        d->apply_setting("org.freedesktop.appearance", "contrast", v, false);
    if (d->read("org.gnome.desktop.interface", "text-scaling-factor", v))
        d->apply_setting("org.gnome.desktop.interface", "text-scaling-factor", v, false);
    if (d->read("org.gnome.desktop.interface", "enable-animations", v))
        d->apply_setting("org.gnome.desktop.interface", "enable-animations", v, false);
    d->bus.add_match("type='signal',interface='org.freedesktop.portal.Settings',member='SettingChanged'",
                     [this](const Message& m) {
                         if (m.body.size() >= 3)
                             d->apply_setting(m.body[0].str(), m.body[1].str(), m.body[2], true);
                     });
    return true;
}

bool Services::running() const { return d->started && d->bus.connected(); }
int  Services::fd() const { return d->bus.fd(); }
int  Services::next_timeout_ms() const { return d->bus.next_timeout_ms(); }
dbus::Connection& Services::bus() { return d->bus; }

bool Services::dispatch()
{
    const bool ok = d->bus.dispatch();
    for (uint32_t id : d->dead_matches)
        d->bus.remove_match(id);
    d->dead_matches.clear();
    return ok;
}

const Theme& Services::theme() const { return d->theme; }
void Services::set_theme_callback(std::function<void(const Theme&)> cb) { d->theme_cb = std::move(cb); }
bool Services::read_setting(const std::string& ns, const std::string& key, dbus::Value& value)
{
    return running() && d->read(ns, key, value);
}
void Services::set_parent_window(const std::string& handle) { d->parent = handle; }
void Services::set_open_callback(std::function<void(const std::vector<std::string>&, const std::string&)> cb)
{
    d->open_cb = std::move(cb);
}

//-----------------------------------------------------------------------------
// Files
//-----------------------------------------------------------------------------

namespace {
void answer(PickDone done, PickResult r)
{
    dil::post([done, r]() { done(r); });
}

// The FileChooser's current_folder: the path as bytes, its NUL with it.
void start_in(Value& options, const std::string& start_dir)
{
    if (start_dir.empty())
        return;
    std::string bytes = start_dir;
    bytes.push_back('\0');
    options.dict_set("current_folder", Value::Bytes(bytes));
}
} // namespace

bool Services::open_file(const OpenRequest& q, PickDone done)
{
    if (!running())
        return false;
    Value o = Value::Dict();
    o.dict_set("multiple", Value::Bool(q.multiple));
    if (!q.filters.empty())
        o.dict_set("filters", filters_value(q.filters));
    start_in(o, q.start_dir);
    return d->portal_request("org.freedesktop.portal.FileChooser", "OpenFile",
                      { Value::String(d->parent), Value::String(q.title.empty() ? "Open" : q.title) }, o,
                      [q, done](uint32_t code, const Value& res) {
                          PickResult r;
                          if (code != 0)
                          {
                              if (code == 2)
                                  r.error = res.dict_find("error") ? res.dict_find("error")->str() : "the Open dialog failed";
                              answer(done, r);
                              return;
                          }
                          const Value* uris = res.dict_find("uris");
                          if (q.multiple)
                          {
                              // Every file, as they are: dest_path is for one.
                              if (uris)
                                  for (const Value& u : uris->items)
                                  {
                                      std::string p;
                                      if (path_from_file_uri(u.s, p))
                                          r.paths.push_back(p);
                                  }
                              r.ok = !r.paths.empty();
                              if (r.ok)
                              {
                                  r.path = r.paths.front();
                                  r.name = basename_of(r.path);
                              }
                              else
                                  r.error = "the portal returned no local file";
                              answer(done, r);
                              return;
                          }
                          std::string  path;
                          if (!uris || uris->items.empty() || !path_from_file_uri(uris->items[0].s, path))
                          {
                              r.error = "the portal returned no local file";
                              answer(done, r);
                              return;
                          }
                          r.name = basename_of(path);
                          if (q.dest_path.empty())
                          {
                              r.ok   = true;
                              r.path = path;
                          }
                          else if (copy_file(path, q.dest_path))
                          {
                              r.ok   = true;
                              r.path = q.dest_path;
                          }
                          else
                              r.error = "cannot copy to " + q.dest_path;
                          answer(done, r);
                      });
}

bool Services::pick_folder(const FolderRequest& q, PickDone done)
{
    if (!running())
        return false;
    Value o = Value::Dict();
    o.dict_set("multiple", Value::Bool(false));
    o.dict_set("directory", Value::Bool(true));
    start_in(o, q.start_dir);
    if (!q.accept_label.empty())
        o.dict_set("accept_label", Value::String(q.accept_label));
    return d->portal_request("org.freedesktop.portal.FileChooser", "OpenFile",
                      { Value::String(d->parent), Value::String(q.title.empty() ? "Choose a folder" : q.title) }, o,
                      [done](uint32_t code, const Value& res) {
                          PickResult r;
                          if (code != 0)
                          {
                              if (code == 2)
                                  r.error = res.dict_find("error") ? res.dict_find("error")->str() : "the folder dialog failed";
                              answer(done, r);
                              return;
                          }
                          const Value* uris = res.dict_find("uris");
                          std::string  path;
                          if (!uris || uris->items.empty() || !path_from_file_uri(uris->items[0].s, path))
                          {
                              r.error = "the portal returned no local folder";
                              answer(done, r);
                              return;
                          }
                          r.ok   = true;
                          r.path = path;
                          r.name = basename_of(path);
                          answer(done, r);
                      });
}

bool Services::save_file(const SaveRequest& q, PickDone done)
{
    if (!running())
        return false;
    Value o = Value::Dict();
    // current_name is a name; a whole path suggested offers its last part.
    if (!q.suggested_name.empty())
        o.dict_set("current_name", Value::String(basename_of(q.suggested_name)));
    if (!q.filters.empty())
        o.dict_set("filters", filters_value(q.filters));
    start_in(o, q.start_dir);
    return d->portal_request("org.freedesktop.portal.FileChooser", "SaveFile",
                      { Value::String(d->parent), Value::String(q.title.empty() ? "Save" : q.title) }, o,
                      [q, done](uint32_t code, const Value& res) {
                          PickResult r;
                          if (code != 0)
                          {
                              if (code == 2)
                                  r.error = res.dict_find("error") ? res.dict_find("error")->str() : "the Save dialog failed";
                              answer(done, r);
                              return;
                          }
                          const Value* uris = res.dict_find("uris");
                          std::string  path;
                          if (!uris || uris->items.empty() || !path_from_file_uri(uris->items[0].s, path))
                          {
                              r.error = "the portal returned no local file";
                              answer(done, r);
                              return;
                          }
                          // The portal has no defaultSuffix: the dialog's rule
                          // after the fact, with the filter the person left
                          // chosen (current_filter: its label, then patterns).
                          // Its overwrite question was about the name typed.
                          if (!q.default_suffix.empty())
                          {
                              const FileFilter* chosen = nullptr;
                              const Value*      cur    = res.dict_find("current_filter");
                              if (cur && !cur->items.empty())
                                  for (const FileFilter& f : q.filters)
                                      if (f.label == cur->items[0].str())
                                          chosen = &f;
                              path = with_default_suffix(path, q.default_suffix, chosen);
                          }
                          r.name = basename_of(path);
                          if (q.source_path.empty())
                          {
                              // Nothing to copy: the place, for the app to write.
                              r.ok   = true;
                              r.path = path;
                          }
                          else if (copy_file(q.source_path, path))
                          {
                              r.ok   = true;
                              r.path = path;
                          }
                          else
                              r.error = "cannot write " + path;
                          answer(done, r);
                      });
}

bool Services::share_file(const std::string& absolute_path, const std::string& mime, const std::string& title)
{
    if (!running())
        return false;
    SaveRequest q;
    q.title          = title.empty() ? "Share" : title;
    q.suggested_name = basename_of(absolute_path);
    q.mime_type      = mime;
    q.source_path    = absolute_path;
    Impl* impl       = d.get();
    return save_file(q, [impl](const PickResult& r) {
        if (!r.ok || !impl->bus.connected())
            return;
        impl->bus.call_async(Message::method_call("org.freedesktop.FileManager1", "/org/freedesktop/FileManager1",
                                                  "org.freedesktop.FileManager1", "ShowItems",
                                                  { Value::StringArray({ file_uri_from_path(r.path) }), Value::String("") }),
                             [](const Message&) {});
    });
}

//-----------------------------------------------------------------------------
// Opening
//-----------------------------------------------------------------------------

namespace {
bool xdg_open(const std::string& what)
{
    char* argv[] = { (char*)"xdg-open", (char*)what.c_str(), nullptr };
    pid_t pid    = 0;
    if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) != 0)
        return false;
    // Reaped when it ends, off the frame thread: never waited for, each open left a
    // zombie for the rest of the app's life (review 2026-11-06b).
    std::thread([pid] {
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        {
        }
    }).detach();
    return true;
}
} // namespace

bool Services::open_url(const std::string& url)
{
    if (url.empty())
        return false;
    if (!running())
        return xdg_open(url);
    Value o = Value::Dict();
    if (d->portal_request("org.freedesktop.portal.OpenURI", "OpenURI", { Value::String(d->parent), Value::String(url) }, o,
                          [url](uint32_t code, const Value&) {
                              // 0 opened, 1 the person cancelled; 2 the portal could not (no service, no handler).
                              if (code == 2)
                                  xdg_open(url);
                          }))
        return true;
    return xdg_open(url);
}

bool Services::open_local_file(const std::string& path)
{
    if (path.empty())
        return false;
    if (running())
    {
        const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd >= 0)
        {
            Value o = Value::Dict();
            const bool sent =
                d->portal_request("org.freedesktop.portal.OpenURI", "OpenFile", { Value::String(d->parent), Value::Fd(fd) }, o,
                                  [path](uint32_t code, const Value&) {
                                      if (code == 2)
                                          xdg_open(path);
                                  });
            // The message was encoded and written inside call_async; the descriptor is ours to close.
            ::close(fd);
            if (sent)
                return true;
        }
    }
    return xdg_open(path);
}

//-----------------------------------------------------------------------------
// Keep awake
//-----------------------------------------------------------------------------

void Services::set_keep_awake(bool on, const std::string& reason)
{
    if (!running())
        return;
    Impl& i = *d;
    if (on)
    {
        i.inhibit_wanted = true;
        if (!i.inhibit_handle.empty() || i.inhibit_pending)
            return;
        i.inhibit_pending = true;
        Value o           = Value::Dict();
        o.dict_set("reason", Value::String(reason));
        o.dict_set("handle_token", Value::String("dil" + std::to_string(i.next_token++)));
        Impl* impl = d.get();
        i.bus.call_async(Message::method_call(kPortalName, kPortalPath, "org.freedesktop.portal.Inhibit", "Inhibit",
                                              { Value::String(i.parent), Value::Uint32(4 | 8), o }),
                         [impl](const Message& r) {
                             impl->inhibit_pending = false;
                             if (r.is_error() || r.body.empty())
                             {
                                 dil::log_info("platform", "Inhibit portal: %s", r.error_text().c_str());
                                 return;
                             }
                             impl->inhibit_handle = r.body[0].s;
                             // Released while the call was in flight.
                             if (!impl->inhibit_wanted)
                             {
                                 impl->bus.call_async(Message::method_call(kPortalName, impl->inhibit_handle,
                                                                           "org.freedesktop.portal.Request", "Close"),
                                                      [](const Message&) {});
                                 impl->inhibit_handle.clear();
                             }
                         });
    }
    else
    {
        i.inhibit_wanted = false;
        if (i.inhibit_handle.empty())
            return;
        i.bus.call_async(Message::method_call(kPortalName, i.inhibit_handle, "org.freedesktop.portal.Request", "Close"),
                         [](const Message&) {});
        i.inhibit_handle.clear();
    }
}

bool Services::keep_awake() const { return d->inhibit_wanted; }

//-----------------------------------------------------------------------------
// Single instance
//-----------------------------------------------------------------------------

bool Services::acquire_single_instance(const std::vector<std::string>& args, bool hand_over)
{
    if (!running())
        return true;
    Impl& i = *d;
    std::string path = "/" + i.app_id;
    for (char& c : path)
        if (c == '.' || c == '-')
            c = c == '.' ? '/' : '_';

    i.bus.export_object(path, [this](const Message& call, std::vector<Value>&, std::string& en, std::string& et) {
        if (call.interface != "org.freedesktop.Application")
        {
            en = "org.freedesktop.DBus.Error.UnknownInterface";
            et = call.interface;
            return false;
        }
        std::string token;
        const Value* pd = nullptr;
        std::vector<std::string> paths;
        if (call.member == "Open" && call.body.size() >= 2)
        {
            for (const Value& u : call.body[0].items)
            {
                std::string p;
                if (path_from_file_uri(u.s, p))
                {
                    paths.push_back(p);
                    dil::platform::deliver_open_file(p);
                }
#if DIL_INBOUND
                else if (dil::platform::is_link(u.s))
                    dil::platform::deliver_link(u.s, false);   // dil_app LINKS
#endif
            }
            pd = &call.body[1];
        }
        else if (call.member == "Activate" && !call.body.empty())
            pd = &call.body[0];
        else if (call.member == "ActivateAction" && call.body.size() >= 3)
            pd = &call.body[2];
        else
        {
            en = "org.freedesktop.DBus.Error.UnknownMethod";
            et = call.member;
            return false;
        }
        if (pd)
            if (const Value* t = pd->dict_find("activation-token"))
                token = t->str();
        if (d->open_cb)
            d->open_cb(paths, token);
        return true;
    });
    const uint32_t r = i.bus.request_name(i.app_id, dbus::kNameDoNotQueue);
    if (r == 0 || r == dbus::kNamePrimaryOwner || r == dbus::kNameAlreadyOwner)
    {
        i.owns_name = r != 0;
        return true;
    }
    // Somebody has it: hand over the arguments, then this launch is done.
    i.bus.unexport_object(path);
    if (!hand_over)
        return true;
    std::vector<std::string> uris;
    for (const std::string& a : args)
    {
        if (a.empty())
            continue;
        if (a.find("://") != std::string::npos)
            uris.push_back(a);
#if DIL_INBOUND
        else if (dil::platform::is_link(a))
            uris.push_back(a);   // "myapp:item", no slashes
#endif
        else
        {
            char full[4096];
            uris.push_back(file_uri_from_path(realpath(a.c_str(), full) ? std::string(full) : a));
        }
    }
    Value pd = Value::Dict();
    const char* token = getenv("XDG_ACTIVATION_TOKEN");
    if (!token || !*token)
        token = getenv("DESKTOP_STARTUP_ID");
    if (token && *token)
        pd.dict_set("activation-token", Value::String(token));
    Message reply;
    std::string err;
    const bool sent = uris.empty()
        ? i.bus.call(Message::method_call(i.app_id, path, "org.freedesktop.Application", "Activate", { pd }), reply, err, 5000)
        : i.bus.call(Message::method_call(i.app_id, path, "org.freedesktop.Application", "Open",
                                          { Value::StringArray(uris), pd }), reply, err, 5000);
    // If the owner could not take it (a dead one that never released), this launch is the app after all.
    return sent && !reply.is_error() ? false : true;
}

//-----------------------------------------------------------------------------
// Secrets
//-----------------------------------------------------------------------------

void Services::set_secret_autostart(bool on)
{
    std::lock_guard<std::mutex> lock(d->smu);
    d->sautostart = on;
}

bool Services::secret_available()
{
    std::lock_guard<std::mutex> lock(d->smu);
    return d->secret_connect();
}

bool Services::secret_seal(const std::string& key_name, const std::string& plain, std::string& sealed)
{
    std::lock_guard<std::mutex> lock(d->smu);
    Impl& i = *d;
    if (!i.secret_connect())
        return false;
    if (!i.secret_unlock(i.scollection))
        return false;   // (already unlocked collections answer with no prompt)
    const std::string id = random_hex(16);

    Value props = Value::Dict();
    // CreateItem's properties are a{sv} with fully qualified names; dict_set wraps in a variant.
    props.dict_set("org.freedesktop.Secret.Item.Label", Value::String(i.app_id + ": " + key_name));
    props.dict_set("org.freedesktop.Secret.Item.Attributes", i.attributes(key_name, id));
    Value secret = Value::Struct({ Value::Path(i.ssession), Value::Bytes(""), Value::Bytes(plain),
                                   Value::String("application/octet-stream") });
    Message reply;
    std::string err;
    if (!i.sconn.call(Message::method_call("org.freedesktop.secrets", i.scollection, "org.freedesktop.Secret.Collection",
                                           "CreateItem", { props, secret, Value::Bool(false) }),
                      reply, err, 10000) ||
        reply.is_error() || reply.body.size() < 2)
        return false;
    if (!i.secret_prompt(reply.body[1].s))
        return false;
    sealed = "dilsecret1:" + id;
    i.secret_drop_others(key_name, id);
    return true;
}

bool Services::secret_open(const std::string& key_name, const std::string& sealed, std::string& plain)
{
    static const char kPrefix[] = "dilsecret1:";
    if (sealed.compare(0, sizeof kPrefix - 1, kPrefix) != 0)
        return false;
    const std::string id = sealed.substr(sizeof kPrefix - 1);
    std::lock_guard<std::mutex> lock(d->smu);
    Impl& i = *d;
    if (!i.secret_connect())
        return false;
    Message reply;
    std::string err;
    if (!i.sconn.call(Message::method_call("org.freedesktop.secrets", "/org/freedesktop/secrets",
                                           "org.freedesktop.Secret.Service", "SearchItems", { i.attributes(key_name, id) }),
                      reply, err, 10000) ||
        reply.is_error() || reply.body.size() < 2)
        return false;
    std::string item;
    if (!reply.body[0].items.empty())
        item = reply.body[0].items[0].s;
    else if (!reply.body[1].items.empty())
    {
        item = reply.body[1].items[0].s;
        if (!i.secret_unlock(item))
            return false;
    }
    if (item.empty())
        return false;
    if (!i.sconn.call(Message::method_call("org.freedesktop.secrets", item, "org.freedesktop.Secret.Item", "GetSecret",
                                           { Value::Path(i.ssession) }),
                      reply, err, 10000) ||
        reply.is_error() || reply.body.empty() || reply.body[0].items.size() < 3)
        return false;
    plain = reply.body[0].items[2].s;
    return true;
}

//-----------------------------------------------------------------------------
// The hooks
//-----------------------------------------------------------------------------

namespace {

bool hook_open(const OpenRequest& q, PickDone done) { return g_installed && g_installed->open_file(q, std::move(done)); }
bool hook_save(const SaveRequest& q, PickDone done) { return g_installed && g_installed->save_file(q, std::move(done)); }
bool hook_folder(const FolderRequest& q, PickDone done)
{
    return g_installed && g_installed->pick_folder(q, std::move(done));
}
bool hook_share(const std::string& path, const std::string& mime, const std::string& title)
{
    return g_installed && g_installed->share_file(path, mime, title);
}
bool hook_url(const char* url) { return g_installed && g_installed->open_url(url ? url : ""); }

std::vector<std::string> hook_locations(int kind)
{
    const char* h = getenv("HOME");
    if (!h)
        return {};
    const char* cfg = getenv("XDG_CONFIG_HOME");
    const std::string file = (cfg && *cfg ? std::string(cfg) : std::string(h) + "/.config") + "/user-dirs.dirs";
    std::ifstream in(file);
    if (!in)
        return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return locations_from_user_dirs(ss.str(), h, kind);
}

} // namespace

#if DIL_CAMERA
namespace {

std::atomic<bool> g_capturing{ false };

// The first camera, on a worker (it takes a second), written as the path's kind says
// (CAMERA; rdil: rdil-host-linux's portal.rs capture_photo).
bool hook_photo(const std::string& path_under_files_dir, PickDone done)
{
    if (path_under_files_dir.empty() || path_under_files_dir.find("..") != std::string::npos ||
        g_capturing.exchange(true))
        return false;
    const std::string full = files_dir() + "/" + path_under_files_dir;
    std::thread([full, done]() {
        std::vector<uint8_t>     rgba;
        std::vector<std::string> notes;
        int                      w = 0, h = 0;
        std::string              error;
        bool                     ok = v4l2::capture_frame(rgba, w, h, error, notes);
        for (const std::string& n : notes)
            ::dil::log_info("dil", "%s", n.c_str());
        if (ok)
        {
            const size_t cut = full.find_last_of('/');
            for (size_t i = 1; cut != std::string::npos && i <= cut; ++i)
                if (i == cut || full[i] == '/')
                    mkdir(full.substr(0, i).c_str(), 0755);
            ok = ::dil::write_image_file(full, rgba.data(), w, h, 90);
            if (!ok)
                error = "the picture could not be written";
        }
        dil::post([done, ok, full, error]() {
            PickResult r;
            r.ok    = ok;
            r.path  = ok ? full : std::string();
            r.name  = ok ? full.substr(full.find_last_of('/') + 1) : std::string();
            r.error = ok ? std::string() : error;
            g_capturing.store(false);
            done(r);
        });
    }).detach();
    return true;
}

} // namespace
#endif

void install_camera()
{
#if DIL_CAMERA
    set_photo_hook(&hook_photo);
#endif
}

void Services::install()
{
    g_installed = this;
    set_pick_hooks(&hook_open, &hook_save, nullptr);
    set_folder_hook(&hook_folder);
    set_share_hook(&hook_share);
    dil::url::set_open_hook(&hook_url);
    set_standard_locations_hook(&hook_locations);
}

} // namespace linuxsvc
} // namespace platform

//-----------------------------------------------------------------------------
// dil::secret on Linux
//-----------------------------------------------------------------------------

namespace secret {
bool linux_available() { auto* s = platform::linuxsvc::installed(); return s && s->running() && s->secret_available(); }
bool linux_seal(const std::string& k, const std::string& p, std::string& out)
{
    auto* s = platform::linuxsvc::installed();
    return s && s->running() && s->secret_seal(k, p, out);
}
bool linux_open(const std::string& k, const std::string& b, std::string& out)
{
    auto* s = platform::linuxsvc::installed();
    return s && s->running() && s->secret_open(k, b, out);
}
} // namespace secret

//-----------------------------------------------------------------------------
// The screen under the pointer, and a word before there is a window
//-----------------------------------------------------------------------------

namespace platform {

namespace {

bool       g_has_start_screen = false;
ScreenRect g_start_screen;

// Xlib's and XRandR's, by hand: a short connection of its own before the host
// opens its display, through dlopen like everything else on Linux.
struct MonitorInfo   // XRRMonitorInfo
{
    unsigned long  name;
    int            primary, automatic, noutput;
    int            x, y, width, height, mwidth, mheight;
    unsigned long* outputs;
};

bool x11_pointer_screen(ScreenRect& out)
{
    void* x = ::dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    if (!x)
        return false;
    auto open_display = (void* (*)(const char*))::dlsym(x, "XOpenDisplay");
    auto close_display = (int (*)(void*))::dlsym(x, "XCloseDisplay");
    auto default_root = (unsigned long (*)(void*))::dlsym(x, "XDefaultRootWindow");
    auto query_pointer = (int (*)(void*, unsigned long, unsigned long*, unsigned long*, int*, int*, int*, int*,
                                  unsigned*))::dlsym(x, "XQueryPointer");
    if (!open_display || !close_display || !default_root || !query_pointer)
        return false;
    void* dpy = open_display(nullptr);
    if (!dpy)
        return false;
    const unsigned long root = default_root(dpy);
    unsigned long       r = 0, c = 0;
    int                 px = 0, py = 0, wx = 0, wy = 0;
    unsigned            mask  = 0;
    bool                found = false;
    if (query_pointer(dpy, root, &r, &c, &px, &py, &wx, &wy, &mask))
    {
        if (void* rr = ::dlopen("libXrandr.so.2", RTLD_NOW | RTLD_LOCAL))
        {
            auto get_monitors = (MonitorInfo * (*)(void*, unsigned long, int, int*))::dlsym(rr, "XRRGetMonitors");
            auto free_monitors = (void (*)(MonitorInfo*))::dlsym(rr, "XRRFreeMonitors");
            if (get_monitors && free_monitors)
            {
                int          n = 0;
                MonitorInfo* m = get_monitors(dpy, root, 1, &n);
                for (int i = 0; m && i < n && !found; ++i)
                    if (px >= m[i].x && py >= m[i].y && px < m[i].x + m[i].width && py < m[i].y + m[i].height)
                    {
                        out.x = m[i].x;
                        out.y = m[i].y;
                        out.w = m[i].width;
                        out.h = m[i].height;
                        found = true;
                    }
                if (m)
                    free_monitors(m);
            }
        }
    }
    close_display(dpy);
    return found;
}

bool show_with(const char* const* argv)
{
    pid_t pid = 0;
    if (::posix_spawnp(&pid, argv[0], nullptr, nullptr, const_cast<char* const*>(argv), environ) != 0)
        return false;
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR)
    {
    }
    return WIFEXITED(status) && WEXITSTATUS(status) != 127;
}

} // namespace

namespace linuxsvc {
bool start_screen(ScreenRect& out)
{
    if (g_has_start_screen)
        out = g_start_screen;
    return g_has_start_screen;
}
} // namespace linuxsvc

bool pointer_screen(ScreenRect& out)
{
    // The same choice as create_display(): Wayland when it is there, unless told otherwise.
    const char* force = ::getenv("DIL_BACKEND");
    const char* wl    = ::getenv("WAYLAND_DISPLAY");
    if (!(force && !::strcmp(force, "x11")) && ((force && !::strcmp(force, "wayland")) || (wl && *wl)))
        return false;
    return x11_pointer_screen(out);
}

void start_on_screen(const ScreenRect& screen)
{
    g_start_screen     = screen;
    g_has_start_screen = true;
}

void message_box(const std::string& title, const std::string& text)
{
    ::fprintf(stderr, "%s\n", text.c_str());
    const char* dsp = ::getenv("DISPLAY");
    const char* wl  = ::getenv("WAYLAND_DISPLAY");
    if (!(dsp && *dsp) && !(wl && *wl))
        return;
    const std::string t = "--title=" + title, m = "--text=" + text;
    const char* const zenity[] = { "zenity", "--info", "--no-markup", t.c_str(), m.c_str(), nullptr };
    if (show_with(zenity))
        return;
    const char* const kdialog[] = { "kdialog", "--title", title.c_str(), "--msgbox", text.c_str(), nullptr };
    show_with(kdialog);
}

} // namespace platform

} // namespace dil
