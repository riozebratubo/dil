// dil::platform on a desktop: dil/platform/dil_platform.h for Windows (the
// shipping host and the preview), with a plain-POSIX fallback so the runtime
// still links anywhere.
//
// Directories, following the app's identity (dil::platform::set_app_id()):
//
//   identity set   %LOCALAPPDATA%\<id>\{files,cache}          (a shipped app)
//   identity unset %LOCALAPPDATA%\dil\<exe name>\{files,cache} (the preview, a
//                  test: two of them never share a cache)
//   Linux          identity set   $XDG_DATA_HOME/<id>, $XDG_CACHE_HOME/<id>
//                  identity unset $XDG_DATA_HOME/dil/<exe name>, ...  (as on Windows)
//                  ~/.local/share and ~/.cache when those are not set
//   macOS          ~/Library/Application Support/<id>, ~/Library/Caches/<id>
//
//   iOS            the same, under the app's container ($HOME is the sandbox); external_dir() is Documents
//
//   other POSIX    the Linux rule

#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_ascii.h"
#include "dil/platform/dil_system_info.h"

#include <stdlib.h>
#include <string.h>

#include <cctype>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#ifdef _MSC_VER
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#endif
#else
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <stdint.h>
#include <sys/sysctl.h>
#include <uuid/uuid.h>
#else
#include <sys/utsname.h>
#if defined(__linux__)
#include <dirent.h>
#endif
#endif
#endif

namespace dil {
namespace platform {

namespace {

std::string g_app_id;
void (*g_locale_hook)(const std::string&) = nullptr;
std::string g_last_locale;
std::vector<std::string> g_last_locales;
void (*g_locale_listeners[8])() = {};
int g_locale_listener_count = 0;
bool (*g_share_hook)(const std::string&, const std::string&, const std::string&) = nullptr;
bool (*g_share_items_hook)(const std::string&, const std::vector<std::string>&, const std::string&,
                           const std::string&) = nullptr;

#if defined(_WIN32)

std::wstring widen(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n : 0), L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w, int len = -1)
{
    if (!w)
        return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return std::string();
    std::string s((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, len, &s[0], n, nullptr, nullptr);
    while (!s.empty() && s.back() == '\0')
        s.pop_back();
    return s;
}

std::string exe_stem()
{
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH)
        return "dil";
    std::string  path = narrow(buf, (int)n);
    const size_t slash = path.find_last_of("/\\");
    std::string  name  = slash == std::string::npos ? path : path.substr(slash + 1);
    const size_t dot   = name.rfind('.');
    if (dot != std::string::npos)
        name.erase(dot);
    return name.empty() ? std::string("dil") : name;
}

std::string local_app_data()
{
    PWSTR p = nullptr;
    std::string out;
    if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &p)))
        out = narrow(p);
    if (p)
        ::CoTaskMemFree(p);
    if (out.empty())
    {
        wchar_t tmp[MAX_PATH] = {};
        if (::GetTempPathW(MAX_PATH, tmp))
            out = narrow(tmp);
        while (!out.empty() && (out.back() == '\\' || out.back() == '/'))
            out.pop_back();
    }
    return out;
}

// mkdir -p. Existing is fine.
void make_dirs(const std::string& path)
{
    if (path.empty())
        return;
    std::wstring w = widen(path);
    for (size_t i = 1; i < w.size(); ++i)
        if (w[i] == L'\\' || w[i] == L'/')
        {
            const wchar_t c = w[i];
            w[i]            = 0;
            ::CreateDirectoryW(w.c_str(), nullptr);
            w[i] = c;
        }
    ::CreateDirectoryW(w.c_str(), nullptr);
}

// The folder holding files/ and cache/.
std::string base_dir()
{
    const std::string root = local_app_data();
    if (root.empty())
        return std::string();
    return g_app_id.empty() ? root + "\\dil\\" + exe_stem() : root + "\\" + g_app_id;
}

constexpr char kSep = '\\';

#else

std::string exe_stem()
{
    char          buf[4096] = { 0 };
#if defined(__linux__)
    const ssize_t n         = readlink("/proc/self/exe", buf, sizeof buf - 1);
#elif defined(__APPLE__)
    uint32_t size = sizeof buf - 1;
    const ssize_t n = _NSGetExecutablePath(buf, &size) == 0 ? (ssize_t)strlen(buf) : -1;
#else
    const ssize_t n         = readlink("/proc/self/exe", buf, sizeof buf - 1);
#endif
    if (n <= 0)
        return "dil";
    std::string  path(buf, buf + n);
    const size_t slash = path.find_last_of('/');
    std::string  name  = slash == std::string::npos ? path : path.substr(slash + 1);
    return name.empty() ? std::string("dil") : name;
}

std::string env_or(const char* name, const std::string& fallback)
{
    const char* v = getenv(name);
    return v && *v ? std::string(v) : fallback;
}

void make_dirs(const std::string& path)
{
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/')
            mkdir(path.substr(0, i).c_str(), 0755);
}

constexpr char kSep = '/';

#endif

std::string dir_under(const char* leaf)
{
#if defined(_WIN32)
    const std::string base = base_dir();
    if (base.empty())
        return std::string();
    const std::string d = base + kSep + leaf;
#else
    const std::string home = env_or("HOME", "/tmp");
    // A shipped app (an identity set) owns <root>/<id>; a preview or a test shares
    // <root>/dil/<exe name>, so two of them never share a cache.
    const std::string id   = g_app_id.empty() ? "dil/" + exe_stem() : g_app_id;
    const bool        cache = strcmp(leaf, "cache") == 0;
#if defined(__APPLE__)
    const std::string d = home + (cache ? "/Library/Caches/" : "/Library/Application Support/") + id;
#else
    const std::string d = (cache ? env_or("XDG_CACHE_HOME", home + "/.cache")
                                 : env_or("XDG_DATA_HOME", home + "/.local/share")) +
                          "/" + id;
#endif
#endif
    make_dirs(d);
    return d;
}

} // namespace

std::string files_dir() { return dir_under("files"); }
std::string cache_dir() { return dir_under("cache"); }

// A desktop has no storage another program can see and this one can write
// without asking; the honest answer is the files directory. iOS has one: Documents, which the Files app shows
// when the manifest says so (IosManifest.json "files_visible").
#if defined(DIL_IOS)
std::string external_dir()
{
    const std::string d = env_or("HOME", "/tmp") + "/Documents";
    make_dirs(d);
    return d;
}
#else
std::string external_dir() { return files_dir(); }
#endif

std::string app_id() { return g_app_id.empty() ? exe_stem() : g_app_id; }

void set_app_id(const std::string& id) { g_app_id = id; }

std::vector<std::string> arguments()
{
    std::vector<std::string> out;
#if defined(_WIN32)
    int     n    = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &n);
    for (int i = 1; argv && i < n; ++i)
        out.push_back(narrow(argv[i]));
    if (argv)
        ::LocalFree(argv);
#elif defined(DIL_IOS)
    // An iOS app is not started with arguments a user chose.
#elif defined(__APPLE__)
    const int    argc = *_NSGetArgc();
    char** const argv = *_NSGetArgv();
    for (int i = 1; i < argc; ++i)
    {
        // A Finder launch on older systems adds -psn_0_<n>: not the app's.
        if (::strncmp(argv[i], "-psn_", 5) == 0)
            continue;
        out.push_back(argv[i]);
    }
#else
    FILE* f = ::fopen("/proc/self/cmdline", "rb");
    if (f)
    {
        std::string all;
        char        buf[4096];
        size_t      n;
        while ((n = ::fread(buf, 1, sizeof buf, f)) > 0)
            all.append(buf, n);
        ::fclose(f);
        size_t at    = 0;
        bool   first = true;
        while (at < all.size())
        {
            const size_t end = all.find('\0', at);
            const std::string arg = all.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (!first)
                out.push_back(arg);
            first = false;
            if (end == std::string::npos)
                break;
            at = end + 1;
        }
    }
#endif
    return out;
}

std::string system_locale()
{
#if defined(_WIN32)
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    if (::GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) <= 0)
        return std::string();
    // "pt-BR" -> "pt_BR"; a script tag ("zh-Hans-CN") keeps only language and region.
    std::string s = narrow(name);
    const size_t dash = s.find('-');
    if (dash == std::string::npos)
        return s;
    const std::string lang = s.substr(0, dash);
    const size_t last = s.rfind('-');
    const std::string region = last > dash ? s.substr(last + 1) : s.substr(dash + 1);
    return region.size() == 2 ? lang + "_" + region : lang;
#elif defined(__APPLE__)
    // The system's own (an app started from Finder has no LANG): "pt_BR", "en_US", "zh-Hans_CN" -> "zh_CN".
    std::string s;
    if (CFLocaleRef loc = CFLocaleCopyCurrent())
    {
        char buf[64] = {};
        CFStringRef lang = (CFStringRef)CFLocaleGetValue(loc, kCFLocaleLanguageCode);
        CFStringRef cc   = (CFStringRef)CFLocaleGetValue(loc, kCFLocaleCountryCode);
        if (lang && CFStringGetCString(lang, buf, sizeof buf, kCFStringEncodingUTF8))
            s = buf;
        if (!s.empty() && cc && CFStringGetCString(cc, buf, sizeof buf, kCFStringEncodingUTF8) && buf[0])
            s += std::string("_") + buf;
        CFRelease(loc);
    }
    return s;
#else
    // POSIX order: LC_ALL, then LC_MESSAGES, then LANG; an empty one counts as unset.
    // "pt_BR.UTF-8@euro" -> "pt_BR".
    std::string s;
    for (const char* name : { "LC_ALL", "LC_MESSAGES", "LANG" })
    {
        const char* v = getenv(name);
        if (v && *v)
        {
            s = v;
            break;
        }
    }
    for (const char stop : { '.', '@' })
    {
        const size_t at = s.find(stop);
        if (at != std::string::npos)
            s.erase(at);
    }
    return s == "C" || s == "POSIX" ? std::string() : s;
#endif
}

void set_locale_hook(void (*hook)(const std::string& locale))
{
    g_locale_hook = hook;
    g_last_locale = system_locale();
}

std::vector<std::string> system_locales()
{
    std::vector<std::string> out;
#if defined(_WIN32)
    // The UI languages in the person's order: pt-BR, en-US, each NUL-ended, and a NUL after the last.
    ULONG count = 0, len = 0;
    if (::GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &len) && len > 0)
    {
        std::vector<wchar_t> buf(len);
        if (::GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, buf.data(), &len))
            for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1)
                out.push_back(narrow(p));
    }
#elif defined(__APPLE__)
    if (CFArrayRef langs = CFLocaleCopyPreferredLanguages())
    {
        const CFIndex n = CFArrayGetCount(langs);
        for (CFIndex i = 0; i < n; ++i)
        {
            char buf[64] = {};
            if (CFStringGetCString((CFStringRef)CFArrayGetValueAtIndex(langs, i), buf, sizeof buf,
                                   kCFStringEncodingUTF8))
                out.push_back(buf);
        }
        CFRelease(langs);
    }
#else
    // GNU's $LANGUAGE is the list ("pt_BR:pt:en"), honoured only with a locale set.
    const std::string primary = system_locale();
    if (const char* l = getenv("LANGUAGE"))
        if (*l && !primary.empty())
        {
            std::string all = l;
            size_t at = 0;
            while (at <= all.size())
            {
                size_t c = all.find(':', at);
                if (c == std::string::npos)
                    c = all.size();
                if (c > at)
                    out.push_back(all.substr(at, c - at));
                at = c + 1;
            }
        }
    if (out.empty() && !primary.empty())
        out.push_back(primary);
#endif
    for (std::string& t : out)
        for (char& c : t)
            if (c == '_')
                c = '-';
    if (out.empty())
    {
        std::string one = system_locale();
        for (char& c : one)
            if (c == '_')
                c = '-';
        if (!one.empty())
            out.push_back(one);
    }
    return out;
}

void add_locale_listener(void (*fn)())
{
    if (g_last_locales.empty())
        g_last_locales = system_locales();
    for (int i = 0; i < g_locale_listener_count; ++i)
        if (g_locale_listeners[i] == fn)
            return;
    if (g_locale_listener_count < 8)
        g_locale_listeners[g_locale_listener_count++] = fn;
}

void locale_changed()
{
    // The list: a reorder that keeps the first language is a change for the
    // listeners (dil::i18n), not for the app's one-language hook.
    const std::vector<std::string> all = system_locales();
    if (!all.empty() && all != g_last_locales)
    {
        g_last_locales = all;
        for (int i = 0; i < g_locale_listener_count; ++i)
            g_locale_listeners[i]();
    }
    const std::string now = system_locale();
    if (now.empty() || now == g_last_locale)
        return;
    g_last_locale = now;
    if (g_locale_hook)
        g_locale_hook(now);
}

void set_share_hook(bool (*hook)(const std::string&, const std::string&, const std::string&))
{
    g_share_hook = hook;
}

bool share_file(const std::string& path_under_files_dir, const std::string& mime, const std::string& title)
{
    if (g_share_hook && !path_under_files_dir.empty() && path_under_files_dir.find("..") == std::string::npos)
    {
        std::string full = files_dir() + kSep + path_under_files_dir;
        for (char& c : full)
            if (c == '/' || c == '\\')
                c = kSep;
        if (g_share_hook(full, mime, title))
            return true;
    }
#if defined(_WIN32)
    // Windows' own share UI needs a WinRT interface (W6); until then the shell
    // shows the file selected in Explorer, from where it is one drag or one
    // Send-to away. The path is under files_dir(), and never leaves it.
    if (path_under_files_dir.empty() || path_under_files_dir.find("..") != std::string::npos)
        return false;
    std::string full = files_dir() + "\\" + path_under_files_dir;
    for (char& c : full)
        if (c == '/')
            c = '\\';
    const std::wstring args = L"/select,\"" + widen(full) + L"\"";
    return (INT_PTR)::ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL) > 32;
#else
    (void)path_under_files_dir;
    return false;
#endif
}

void set_share_items_hook(bool (*hook)(const std::string&, const std::vector<std::string>&, const std::string&,
                                       const std::string&))
{
    g_share_items_hook = hook;
}

bool share_text(const std::string& text, const std::string& title)
{
    return g_share_items_hook && g_share_items_hook(text, {}, "text/plain", title);
}

bool share_files(const std::vector<std::string>& paths_under_files_dir, const std::string& mime,
                 const std::string& text, const std::string& title)
{
    std::vector<std::string> full;
    for (const std::string& p : paths_under_files_dir)
    {
        if (p.empty() || p.find("..") != std::string::npos)
            return false;
        std::string f = files_dir() + kSep + p;
        for (char& c : f)
            if (c == '/' || c == '\\')
                c = kSep;
        full.push_back(std::move(f));
    }
    if (g_share_items_hook)
        return g_share_items_hook(text, full, mime, title);
    // No share UI for several things: one file alone goes the single way.
    if (paths_under_files_dir.size() == 1 && text.empty())
        return share_file(paths_under_files_dir[0], mime, title);
    return false;
}

namespace {
void (*g_open_hook)(const std::string&) = nullptr;
std::vector<std::string> g_pending_open;
} // namespace

void set_open_file_hook(void (*hook)(const std::string& path))
{
    g_open_hook = hook;
    if (!hook)
        return;
    std::vector<std::string> pending;
    pending.swap(g_pending_open);
    for (const std::string& p : pending)
        hook(p);
}

void deliver_open_file(const std::string& path)
{
    if (g_open_hook)
        g_open_hook(path);
    else
        g_pending_open.push_back(path);
}

void request_permissions(const std::vector<std::string>&, std::function<void(bool all_granted)> done)
{
    if (done)
        done(true);
}

//-----------------------------------------------------------------------------
// Dil.platform.* -- the system's name, version, machine (dil_screen.h)
//-----------------------------------------------------------------------------

namespace {

#if defined(_WIN32)
std::string utf8(const wchar_t* w)
{
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? (size_t)n - 1 : 0, '\0');
    if (n > 1)
        ::WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
    return out;
}

std::string reg_text(HKEY root, const wchar_t* key, const wchar_t* value, DWORD flags = 0)
{
    wchar_t buf[256];
    DWORD   size = sizeof(buf);
    if (::RegGetValueW(root, key, value, RRF_RT_REG_SZ | flags, nullptr, buf, &size) != ERROR_SUCCESS)
        return std::string();
    std::string out = utf8(buf);
    // Firmware fills these with blanks as often as not.
    while (!out.empty() && (out.back() == ' ' || out.back() == '\0'))
        out.pop_back();
    return out;
}

void fill_system(SystemInfo& s)
{
    // RtlGetVersion: GetVersionEx answers 6.2 to an app without a manifest
    // naming Windows 10.
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOEXW*);
    OSVERSIONINFOEXW ov{};
    ov.dwOSVersionInfoSize = sizeof(ov);
    bool have_ver          = false;
    if (HMODULE nt = ::GetModuleHandleW(L"ntdll.dll"))
        if (auto fn = (RtlGetVersionFn)(void*)::GetProcAddress(nt, "RtlGetVersion"))
            if (fn(&ov) == 0)
            {
                have_ver  = true;
                s.version = std::to_string(ov.dwMajorVersion) + "." + std::to_string(ov.dwMinorVersion) + "." +
                            std::to_string(ov.dwBuildNumber);
            }
    const ULONG build = have_ver ? ov.dwBuildNumber : 0;

    // "Windows 10 Pro": Windows 11 kept Windows 10's ProductName, so the build
    // says which it is.
    const wchar_t* cur = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::string name = reg_text(HKEY_LOCAL_MACHINE, cur, L"ProductName");
    if (build >= 22000 && name.compare(0, 10, "Windows 10") == 0)
        name.replace(8, 2, "11");
    if (!name.empty())
        s.name = name;

    const wchar_t* bios = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
    s.model        = reg_text(HKEY_LOCAL_MACHINE, bios, L"SystemProductName");
    s.manufacturer = reg_text(HKEY_LOCAL_MACHINE, bios, L"SystemManufacturer");

    // The DNS host name, and the
    // MachineGuid from the 64-bit view even in a 32-bit process.
    wchar_t host[256];
    DWORD   host_len = 256;
    if (::GetComputerNameExW(ComputerNameDnsHostname, host, &host_len))
        s.host_name = utf8(host);
    s.machine_id = reg_text(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid",
                            RRF_SUBKEY_WOW6464KEY);

    // The machine's own processor, not the one an x64 build is emulated as on
    // an ARM PC (IsWow64Process2: Windows 10 1709 and later).
    using Wow64Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    if (HMODULE k = ::GetModuleHandleW(L"kernel32.dll"))
        if (auto fn = (Wow64Fn)(void*)::GetProcAddress(k, "IsWow64Process2"))
        {
            USHORT process = 0, native = 0;
            if (fn(::GetCurrentProcess(), &process, &native))
                s.arch = native == 0xAA64 ? "arm64" : native == 0x8664 ? "x86_64"
                       : native == 0x014C ? "i386"  : s.arch;
        }
}
#elif defined(__APPLE__)
std::string sysctl_text(const char* name)
{
    char   buf[256];
    size_t size = sizeof(buf);
    if (sysctlbyname(name, buf, &size, nullptr, 0) != 0 || size == 0)
        return std::string();
    return std::string(buf, strnlen(buf, size));
}

void fill_system(SystemInfo& s)
{
    s.version      = sysctl_text("kern.osproductversion");   // "15.1"
    s.manufacturer = "Apple";
    char host[256] = {};
    if (gethostname(host, sizeof(host) - 1) == 0)
        s.host_name = host;
#if defined(DIL_IOS)
    s.model = sysctl_text("hw.machine");                     // "iPhone16,1"
    s.name  = std::string(s.model.compare(0, 4, "iPad") == 0 ? "iPadOS" : "iOS") +
              (s.version.empty() ? "" : " " + s.version);
#else
    s.model = sysctl_text("hw.model");                       // "MacBookPro18,3"
    s.name  = "macOS" + (s.version.empty() ? std::string() : " " + s.version);
    // An Intel build under Rosetta still runs on Apple silicon.
    int    arm  = 0;
    size_t size = sizeof(arm);
    if (sysctlbyname("hw.optional.arm64", &arm, &size, nullptr, 0) == 0 && arm)
        s.arch = "arm64";
    // The hardware UUID, IOPlatformUUID's value.
    uuid_t                id   = {};
    const struct timespec wait = { 1, 0 };
    if (gethostuuid(id, &wait) == 0)
    {
        uuid_string_t text;
        uuid_unparse_upper(id, text);
        s.machine_id = text;
    }
#endif
}
#else
// One line of a file, its end trimmed: /sys's one-value files.
std::string file_line(const char* path)
{
    std::string out;
    if (FILE* f = fopen(path, "r"))
    {
        char buf[256];
        if (fgets(buf, sizeof(buf), f))
            out = buf;
        fclose(f);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' '))
        out.pop_back();
    return out;
}

void fill_system(SystemInfo& s)
{
    // os-release: what is read (PRETTY_NAME, VERSION_ID, ID).
    FILE* f = fopen("/etc/os-release", "r");
    if (!f)
        f = fopen("/usr/lib/os-release", "r");
    if (f)
    {
        char line[512];
        while (fgets(line, sizeof(line), f))
        {
            std::string l(line);
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
                l.pop_back();
            const size_t eq = l.find('=');
            if (eq == std::string::npos)
                continue;
            const std::string key = l.substr(0, eq);
            std::string       val = l.substr(eq + 1);
            if (val.size() >= 2 && (val[0] == '"' || val[0] == '\'') && val.back() == val[0])
                val = val.substr(1, val.size() - 2);
            if (key == "PRETTY_NAME")     s.name         = val;
            else if (key == "VERSION_ID") s.version      = val;
            else if (key == "ID")         s.product_type = val;
        }
        fclose(f);
    }
    s.model        = file_line("/sys/class/dmi/id/product_name");
    s.manufacturer = file_line("/sys/class/dmi/id/sys_vendor");
    // The machine's unique id: systemd's id, or D-Bus's where there is no systemd.
    s.machine_id = file_line("/etc/machine-id");
    if (s.machine_id.empty())
        s.machine_id = file_line("/var/lib/dbus/machine-id");

    // The machine's processor, which a 32-bit build on a 64-bit one is not.
    struct utsname u;
    if (uname(&u) == 0)
    {
        s.host_name         = u.nodename;
        const std::string m = u.machine;
        s.arch = m == "x86_64" ? "x86_64" : m == "aarch64" || m.compare(0, 5, "armv8") == 0 ? "arm64"
               : m.compare(0, 3, "arm") == 0 ? "arm" : m.size() == 4 && m[0] == 'i' && m.compare(2, 2, "86") == 0
               ? "i386" : m;
    }
}
#endif

} // namespace

Power power()
{
    Power p;
#if defined(_WIN32)
    SYSTEM_POWER_STATUS s;
    if (GetSystemPowerStatus(&s))
    {
        p.known   = true;
        p.plugged = s.ACLineStatus == 1 || (s.BatteryFlag & 128) != 0;   // on AC, or no battery at all
        p.level   = (s.BatteryFlag & 128) || s.BatteryLifePercent > 100 ? -1 : (int)s.BatteryLifePercent;
    }
#elif defined(__linux__)
    // Any mains supply online, else any battery not discharging.
    auto read = [](const std::string& path) {
        std::string out;
        if (FILE* f = fopen(path.c_str(), "r"))
        {
            char buf[64] = {};
            if (fgets(buf, sizeof buf, f))
                out = buf;
            fclose(f);
        }
        while (!out.empty() && (out.back() == '\n' || out.back() == ' '))
            out.pop_back();
        return out;
    };
    bool any = false, battery = false, mains = false, charging = false;
    if (DIR* d = opendir("/sys/class/power_supply"))
    {
        while (dirent* e = readdir(d))
        {
            if (e->d_name[0] == '.')
                continue;
            const std::string base = std::string("/sys/class/power_supply/") + e->d_name + "/";
            const std::string type = read(base + "type");
            if (read(base + "scope") == "Device")
                continue;   // a mouse's or a headset's battery, not this machine's
            any = true;
            if (type == "Mains" && read(base + "online") == "1")
                mains = true;
            if (type == "Battery")
            {
                battery = true;
                const std::string st = read(base + "status");
                charging = charging || st == "Charging" || st == "Full" || st == "Not charging";
                const std::string cap = read(base + "capacity");
                if (!cap.empty())
                    p.level = atoi(cap.c_str());
            }
        }
        closedir(d);
    }
    p.known   = any;
    p.plugged = !battery || mains || charging;
#endif
    return p;
}

const SystemInfo& system_info()
{
    return system_info_from(&fill_system);
}

} // namespace platform
} // namespace dil
