// The user's launchd: see dil_launch_agents.h.

#include "dil/support/macos/dil_launch_agents.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>

#include <cerrno>
#include <climits>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace dil {
namespace launch_agents {
namespace {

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

std::string xml(const std::string& s)
{
    std::string out;
    for (char c : s)
    {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else out += c;
    }
    return out;
}

std::string home()
{
    const char* h = getenv("HOME");
    return h && *h ? std::string(h) : std::string();
}

// [0] the kept one's place, [1] the one that goes at logout.
bool plist_paths(const std::string& app_id, const std::string& label, std::string out[2])
{
    const std::string h = home();
    if (h.empty())
        return false;
    out[0] = h + "/Library/LaunchAgents/" + label + ".plist";
    out[1] = h + "/Library/Application Support/" + app_id + "/dil_launchd/" + label + ".plist";
    return true;
}

bool exists_file(const std::string& p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

void make_dirs(const std::string& path)
{
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/')
            mkdir(path.substr(0, i).c_str(), 0755);
}

std::string domain() { return "gui/" + std::to_string(getuid()); }

// launchctl with `args`; false with its error.
bool launchctl(const std::vector<std::string>& args, std::string& err)
{
    std::vector<char*> av;
    std::string        prog = "/bin/launchctl";
    av.push_back(&prog[0]);
    std::vector<std::string> copy = args;
    for (std::string& a : copy)
        av.push_back(&a[0]);
    av.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawn(&pid, prog.c_str(), nullptr, nullptr, av.data(), environ) != 0)
    {
        err = "launchctl could not be started";
        return false;
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
    {
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
        return true;
    err = "launchctl " + (args.empty() ? std::string() : args[0]) + " failed (" +
          std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : -1) + ")";
    return false;
}

void remove_label(const std::string& label, const std::string paths[2])
{
    if (!exists_file(paths[0]) && !exists_file(paths[1]))
        return;
    std::string err;
    launchctl({ "bootout", domain() + "/" + label }, err);
    unlink(paths[0].c_str());
    unlink(paths[1].c_str());
}

int64_t now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace

std::string label(const std::string& app_id, const std::string& tag)
{
    uint32_t h = 0x811c9dc5u;
    for (unsigned char c : tag)
        h = (h ^ c) * 0x01000193u;
    char hex[16];
    snprintf(hex, sizeof hex, "%08x", h);
    return "dil." + fit(app_id, 64) + "." + fit(tag, 48) + "." + hex;
}

void local_minute(int64_t unix_ms, int out[4])
{
    const int64_t q    = unix_ms + 59999;
    const time_t  secs = (time_t)((q >= 0 ? q / 60000 : (q - 59999) / 60000) * 60);
    struct tm     tm;
    memset(&tm, 0, sizeof tm);
    localtime_r(&secs, &tm);
    out[0] = tm.tm_mon + 1;
    out[1] = tm.tm_mday;
    out[2] = tm.tm_hour;
    out[3] = tm.tm_min;
}

std::string plist_text(const Start& s, const std::string& label, int64_t now, const int minute[4])
{
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
                    "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\">\n<dict>\n";
    x += "  <key>Label</key><string>" + xml(label) + "</string>\n  <key>ProgramArguments</key>\n  <array>\n";
    for (const std::string& a : s.argv)
        x += "    <string>" + xml(a) + "</string>\n";
    x += "  </array>\n";
    const bool due = s.at_unix_ms <= now + 1000;
    if (s.period_ms > 0)
    {
        const int64_t secs = s.period_ms / 1000 < 60 ? 60 : s.period_ms / 1000;
        x += "  <key>StartInterval</key><integer>" + std::to_string(secs) + "</integer>\n";
    }
    else if (!due)
        x += "  <key>StartCalendarInterval</key>\n  <dict><key>Month</key><integer>" + std::to_string(minute[0]) +
             "</integer><key>Day</key><integer>" + std::to_string(minute[1]) + "</integer><key>Hour</key><integer>" +
             std::to_string(minute[2]) + "</integer><key>Minute</key><integer>" + std::to_string(minute[3]) +
             "</integer></dict>\n";
    x += std::string("  <key>RunAtLoad</key><") + (due ? "true" : "false") + "/>\n";
    x += std::string("  <key>ProcessType</key><string>") + (s.interactive ? "Interactive" : "Background") + "</string>\n";
    x += "  <key>AbandonProcessGroup</key><true/>\n";
    x += "</dict>\n</plist>\n";
    return x;
}

bool available() { return exists_file("/bin/launchctl"); }

bool set(const std::string& app_id, const Start& s, std::string& err)
{
    const std::string l = label(app_id, s.tag);
    std::string       paths[2];
    if (!plist_paths(app_id, l, paths))
    {
        err = "no home folder";
        return false;
    }
    int minute[4];
    local_minute(s.at_unix_ms, minute);
    const std::string text = plist_text(s, l, now_ms(), minute);
    remove_label(l, paths);
    const std::string& file = paths[s.persisted ? 0 : 1];
    make_dirs(file.substr(0, file.find_last_of('/')));
    FILE* f = fopen(file.c_str(), "wb");
    if (!f)
    {
        err = file + ": " + strerror(errno);
        return false;
    }
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    fclose(f);
    if (!ok)
    {
        err = file + ": not written";
        return false;
    }
    return launchctl({ "bootstrap", domain(), file }, err);
}

void remove(const std::string& app_id, const std::string& tag)
{
    const std::string l = label(app_id, tag);
    std::string       paths[2];
    if (plist_paths(app_id, l, paths))
        remove_label(l, paths);
}

bool exists(const std::string& app_id, const std::string& tag)
{
    const std::string l = label(app_id, tag);
    std::string       paths[2];
    return plist_paths(app_id, l, paths) && (exists_file(paths[0]) || exists_file(paths[1]));
}

std::string program()
{
    char     buf[4096];
    uint32_t n = sizeof buf;
    if (_NSGetExecutablePath(buf, &n) != 0)
        return std::string();
    char full[PATH_MAX];
    return realpath(buf, full) ? std::string(full) : std::string(buf);
}

void leave_job(int argc, char** argv)
{
    const char* svc = getenv("XPC_SERVICE_NAME");
    if (getenv("DIL_LAUNCHD_CHILD") || !svc || strncmp(svc, "dil.", 4) != 0)
        return;
    setenv("DIL_LAUNCHD_CHILD", "1", 1);
    const std::string exe = program();
    std::vector<char*> av;
    for (int i = 0; i < argc; ++i)
        av.push_back(argv[i]);
    av.push_back(nullptr);
    pid_t pid = 0;
    if (!exe.empty() && posix_spawn(&pid, exe.c_str(), nullptr, nullptr, av.data(), environ) == 0)
        _exit(0);
    unsetenv("DIL_LAUNCHD_CHILD");
}

bool on_mains()
{
    CFTypeRef snap = IOPSCopyPowerSourcesInfo();
    if (!snap)
        return true;
    CFStringRef kind = IOPSGetProvidingPowerSourceType(snap);
    const bool  ac   = !kind || CFStringCompare(kind, CFSTR(kIOPMACPowerKey), 0) == kCFCompareEqualTo;
    CFRelease(snap);
    return ac;
}

} // namespace launch_agents
} // namespace dil
