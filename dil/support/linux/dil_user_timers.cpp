// The user's systemd timers: see dil_user_timers.h.

#include "dil/support/linux/dil_user_timers.h"

#include "dil/support/dil_dbus.h"

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace dil {
namespace linux_timers {
namespace {

const char* const kSystemd = "org.freedesktop.systemd1";
const char* const kPath    = "/org/freedesktop/systemd1";
const char* const kManager = "org.freedesktop.systemd1.Manager";

std::string fit(const std::string& s, size_t n)
{
    std::string out;
    for (char c : s)
    {
        if (out.size() >= n)
            break;
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                        c == '.' || c == '_';
        out += ok ? c : '_';
    }
    return out;
}

std::string unit_dir()
{
    const char* x = getenv("XDG_CONFIG_HOME");
    if (x && *x)
        return std::string(x) + "/systemd/user";
    const char* h = getenv("HOME");
    if (h && *h)
        return std::string(h) + "/.config/systemd/user";
    return std::string();
}

void make_dirs(const std::string& path)
{
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/')
            mkdir(path.substr(0, i).c_str(), 0755);
}

bool write_file(const std::string& path, const std::string& text)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    return fclose(f) == 0 && ok;
}

bool exists_file(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

bool call(dbus::Connection& bus, const char* member, std::vector<dbus::Value> body, std::string& err)
{
    dbus::Message reply;
    if (!bus.call(dbus::Message::method_call(kSystemd, kPath, kManager, member, std::move(body)), reply, err, 10000))
        return false;
    if (reply.is_error())
    {
        err = std::string("systemd ") + member + ": " + reply.error_text();
        return false;
    }
    return true;
}

bool call(dbus::Connection& bus, const char* member, std::vector<dbus::Value> body)
{
    std::string err;
    return call(bus, member, std::move(body), err);
}

int64_t now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int64_t floor_div(int64_t a, int64_t b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0))); }

} // namespace

std::string unit_stem(const std::string& app_id, const std::string& tag)
{
    // FNV-1a, 32 bits: stable across builds and versions
    uint32_t h = 0x811c9dc5u;
    for (unsigned char c : tag)
        h = (h ^ c) * 0x01000193u;
    char hex[16];
    snprintf(hex, sizeof hex, "%08x", h);
    return "dil-" + fit(app_id, 64) + "-" + fit(tag, 48) + "-" + hex;
}

std::string calendar_utc(int64_t unix_ms)
{
    const int64_t secs = floor_div(unix_ms, 1000);
    const int64_t days = floor_div(secs, 86400), rest = secs - days * 86400;
    // the civil date of a day count (Howard Hinnant's algorithm)
    const int64_t z   = days + 719468;
    const int64_t era = floor_div(z, 146097);
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp  = (5 * doy + 2) / 153;
    const int64_t d   = doy - (153 * mp + 2) / 5 + 1;
    const int64_t m   = mp < 10 ? mp + 3 : mp - 9;
    const int64_t y   = yoe + era * 400 + (m <= 2 ? 1 : 0);
    char buf[48];
    snprintf(buf, sizeof buf, "%04lld-%02lld-%02lld %02lld:%02lld:%02lld UTC", (long long)y, (long long)m, (long long)d,
             (long long)(rest / 3600), (long long)(rest / 60 % 60), (long long)(rest % 60));
    return buf;
}

std::string exec_word(const std::string& s)
{
    std::string out = "\"";
    for (char c : s)
    {
        if (c == '\\' || c == '"')
        {
            out += '\\';
            out += c;
        }
        else if (c == '%')
            out += "%%";
        else if (c == '$')
            out += "$$";
        else if (c == '\n')
            out += "\\n";
        else
            out += c;
    }
    return out + "\"";
}

void unit_texts(const Start& s, const std::string& stem, int64_t now, std::string& timer, std::string& service)
{
    const std::string first = s.at_unix_ms > now + 1000
                                  ? "OnCalendar=" + calendar_utc(s.at_unix_ms) + "\nPersistent=true\n"
                                  : std::string("OnActiveSec=1\n");
    std::string again;
    if (s.period_ms > 0)
    {
        const int64_t secs = s.period_ms / 1000 < 60 ? 60 : s.period_ms / 1000;
        again = "OnUnitActiveSec=" + std::to_string(secs) + "s\n";
    }
    timer = "[Unit]\nDescription=" + s.description + "\n\n[Timer]\n" + first + again + "AccuracySec=1s\nUnit=" + stem +
            ".service\n\n[Install]\nWantedBy=timers.target\n";
    std::string exec;
    for (const std::string& a : s.argv)
        exec += (exec.empty() ? "" : " ") + exec_word(a);
    service = "[Unit]\nDescription=" + s.description + "\n" + (s.on_mains ? "ConditionACPower=true\n" : "") +
              "\n[Service]\nType=exec\nExecStart=" + exec + "\n";
}

std::string program()
{
    const char* ai = getenv("APPIMAGE");
    if (ai && *ai)
        return ai;
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    return n > 0 ? std::string(buf, (size_t)n) : std::string();
}

bool available()
{
    dbus::Connection bus;
    std::string      err;
    if (!bus.connect_session(err))
        return false;
    return call(bus, "GetUnit", { dbus::Value::String("default.target") }) || call(bus, "ListUnitFiles", {});
}

bool set(const std::string& app_id, const Start& s, std::string& err)
{
    const std::string stem = unit_stem(app_id, s.tag);
    const std::string dir  = unit_dir();
    if (dir.empty())
    {
        err = "no home folder";
        return false;
    }
    make_dirs(dir);
    std::string timer, service;
    unit_texts(s, stem, now_ms(), timer, service);
    dbus::Connection bus;
    if (!bus.connect_session(err))
        return false;
    // the old one stopped first: its next run would otherwise stand
    call(bus, "StopUnit", { dbus::Value::String(stem + ".timer"), dbus::Value::String("replace") });
    if (!write_file(dir + "/" + stem + ".service", service) || !write_file(dir + "/" + stem + ".timer", timer))
    {
        err = dir + ": " + strerror(errno);
        return false;
    }
    if (!call(bus, "Reload", {}, err))
        return false;
    const dbus::Value files = dbus::Value::StringArray({ stem + ".timer" });
    if (s.persisted)
    {
        if (!call(bus, "EnableUnitFiles", { files, dbus::Value::Bool(false), dbus::Value::Bool(true) }, err))
            return false;
    }
    else
        call(bus, "DisableUnitFiles", { files, dbus::Value::Bool(false) });
    return call(bus, "StartUnit", { dbus::Value::String(stem + ".timer"), dbus::Value::String("replace") }, err);
}

void remove(const std::string& app_id, const std::string& tag)
{
    const std::string stem = unit_stem(app_id, tag);
    const std::string dir  = unit_dir();
    if (dir.empty())
        return;
    const std::string t = dir + "/" + stem + ".timer", sv = dir + "/" + stem + ".service";
    if (!exists_file(t) && !exists_file(sv))
        return;
    dbus::Connection bus;
    std::string      err;
    const bool       up = bus.connect_session(err);
    if (up)
    {
        call(bus, "StopUnit", { dbus::Value::String(stem + ".timer"), dbus::Value::String("replace") });
        call(bus, "DisableUnitFiles", { dbus::Value::StringArray({ stem + ".timer" }), dbus::Value::Bool(false) });
    }
    unlink(t.c_str());
    unlink(sv.c_str());
    if (up)
        call(bus, "Reload", {});
}

bool exists(const std::string& app_id, const std::string& tag)
{
    const std::string dir = unit_dir();
    return !dir.empty() && exists_file(dir + "/" + unit_stem(app_id, tag) + ".timer");
}

} // namespace linux_timers
} // namespace dil
