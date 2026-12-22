// dil::autostart -- see dil_autostart.h. One translation unit for every
// desktop: each system's entry is a few lines of file or registry work.

#include "dil/autostart/dil_autostart.h"

#include "dil/platform/dil_platform.h"

#include <cstdio>
#include <cstdlib>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#pragma comment(lib, "advapi32.lib")
#elif defined(__APPLE__)
#include <TargetConditionals.h>
#include <mach-o/dyld.h>
#include <sys/stat.h>
#include <unistd.h>
#include <climits>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
#define DIL_AUTOSTART_NONE 1
#endif

namespace dil {
namespace autostart {

namespace {

std::string id_of() { return dil::platform::app_id(); }

std::string name_of(const Entry& e) { return e.name.empty() ? id_of() : e.name; }

#if !defined(_WIN32) && !defined(DIL_AUTOSTART_NONE)
std::string env(const char* n)
{
    const char* v = std::getenv(n);
    return v ? v : "";
}

bool read_file(const std::string& path, std::string& out)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char   buf[4096];
    size_t n;
    out.clear();
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, n);
    std::fclose(f);
    return true;
}

// mkdir -p of the folder `path` is in.
void make_parent(const std::string& path)
{
    for (size_t i = 1; i < path.size(); ++i)
        if (path[i] == '/')
            ::mkdir(path.substr(0, i).c_str(), 0755);
}

bool write_file(const std::string& path, const std::string& text, std::string* error)
{
    make_parent(path);
    // Written beside and renamed over, so a crash half way leaves the old one.
    const std::string tmp = path + ".tmp";
    FILE*             f   = std::fopen(tmp.c_str(), "wb");
    if (!f)
    {
        if (error)
            *error = "cannot write " + path;
        return false;
    }
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) != 0 || !ok || std::rename(tmp.c_str(), path.c_str()) != 0)
    {
        std::remove(tmp.c_str());
        if (error)
            *error = "cannot write " + path;
        return false;
    }
    return true;
}

bool remove_file(const std::string& path, std::string* error)
{
    if (std::remove(path.c_str()) == 0 || ::access(path.c_str(), F_OK) != 0)
        return true;
    if (error)
        *error = "cannot remove " + path;
    return false;
}
#endif

} // namespace

#if defined(DIL_AUTOSTART_NONE)

bool supported() { return false; }
bool enabled(const Entry&) { return false; }
std::string executable() { return std::string(); }

bool set(bool, const Entry&, std::string* error)
{
    if (error)
        *error = "this system starts no app at login";
    return false;
}

#elif defined(_WIN32)

namespace {

const wchar_t* const kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
// Where Task Manager's Startup tab and Settings > Apps > Startup keep their
// switch, leaving the Run value alone: a binary value of the same name whose
// first byte is odd (3, 7) when switched off. No value means on.
const wchar_t* const kApprovedKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

bool disabled_by_windows(const std::wstring& value)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kApprovedKey, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return false;
    BYTE  data[16] = {};
    DWORD size = sizeof data, type = 0;
    const bool off = RegQueryValueExW(k, value.c_str(), nullptr, &type, data, &size) == ERROR_SUCCESS &&
                     type == REG_BINARY && size >= 1 && (data[0] & 1) != 0;
    RegCloseKey(k);
    return off;
}

// The app's own switch is the one that counts: its entry's Task Manager
// state is dropped, which Windows reads as enabled.
void clear_windows_switch(const std::wstring& value)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kApprovedKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return;
    RegDeleteValueW(k, value.c_str());
    RegCloseKey(k);
}

std::wstring wide(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const std::wstring& w)
{
    if (w.empty())
        return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// One argument as CommandLineToArgvW reads it back.
std::wstring quote(const std::wstring& a)
{
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos)
        return a;
    std::wstring out = L"\"";
    size_t       slashes = 0;
    for (wchar_t c : a)
    {
        if (c == L'\\')
        {
            ++slashes;
            continue;
        }
        if (c == L'"')
            out.append(slashes * 2 + 1, L'\\');
        else
            out.append(slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

std::wstring command(const Entry& e)
{
    // The executable is always quoted: the Run key's reader splits on the
    // first space otherwise, and C:\Program Files is where it usually lives.
    std::wstring c = L"\"" + wide(executable()) + L"\"";
    for (const std::string& a : e.args)
        c += L" " + quote(wide(a));
    return c;
}

} // namespace

bool supported() { return true; }

std::string executable()
{
    std::wstring buf(MAX_PATH, L'\0');
    for (;;)
    {
        const DWORD n = GetModuleFileNameW(nullptr, &buf[0], (DWORD)buf.size());
        if (n == 0)
            return std::string();
        if (n < buf.size())
        {
            buf.resize(n);
            return narrow(buf);
        }
        buf.resize(buf.size() * 2);
    }
}

bool enabled(const Entry& e)
{
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return false;
    const std::wstring value = wide(id_of());
    DWORD              size = 0, type = 0;
    bool               same = false;
    if (RegQueryValueExW(k, value.c_str(), nullptr, &type, nullptr, &size) == ERROR_SUCCESS &&
        (type == REG_SZ || type == REG_EXPAND_SZ) && size > 0)
    {
        std::wstring buf(size / sizeof(wchar_t) + 1, L'\0');
        if (RegQueryValueExW(k, value.c_str(), nullptr, &type, (BYTE*)&buf[0], &size) == ERROR_SUCCESS)
        {
            buf.resize(wcsnlen(buf.c_str(), buf.size()));
            same = _wcsicmp(buf.c_str(), command(e).c_str()) == 0;
        }
    }
    RegCloseKey(k);
    // Switched off in Task Manager: Windows will not start it, so it is off.
    return same && !disabled_by_windows(value);
}

bool set(bool on, const Entry& e, std::string* error)
{
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) !=
        ERROR_SUCCESS)
    {
        if (error)
            *error = "cannot open the Run key";
        return false;
    }
    const std::wstring value = wide(id_of());
    LONG               r;
    if (on)
    {
        const std::wstring c = command(e);
        r = RegSetValueExW(k, value.c_str(), 0, REG_SZ, (const BYTE*)c.c_str(),
                           (DWORD)((c.size() + 1) * sizeof(wchar_t)));
    }
    else
    {
        r = RegDeleteValueW(k, value.c_str());
        if (r == ERROR_FILE_NOT_FOUND)
            r = ERROR_SUCCESS;
    }
    RegCloseKey(k);
    // On: a "Disabled" left by Task Manager would keep it from starting.
    // Off: the entry has gone, and its Task Manager state goes with it.
    if (r == ERROR_SUCCESS)
        clear_windows_switch(value);
    if (r != ERROR_SUCCESS && error)
        *error = on ? "cannot write the Run key" : "cannot remove the Run key's entry";
    return r == ERROR_SUCCESS;
}

#elif defined(__APPLE__)

namespace {

std::string plist_path() { return env("HOME") + "/Library/LaunchAgents/" + id_of() + ".plist"; }

std::string xml(const std::string& s)
{
    std::string o;
    for (char c : s)
    {
        switch (c)
        {
        case '&': o += "&amp;"; break;
        case '<': o += "&lt;"; break;
        case '>': o += "&gt;"; break;
        case '"': o += "&quot;"; break;
        default: o += c;
        }
    }
    return o;
}

std::string program_arguments(const Entry& e)
{
    std::string s = "    <key>ProgramArguments</key>\n    <array>\n";
    s += "        <string>" + xml(executable()) + "</string>\n";
    for (const std::string& a : e.args)
        s += "        <string>" + xml(a) + "</string>\n";
    return s + "    </array>\n";
}

// Text for inside <!-- -->: XML allows no "--" there and no '-' just before
// the "-->", and launchd ignores a plist that breaks either (an app named
// "Foo -- Pro"). A space goes between such dashes.
std::string comment_text(const std::string& t)
{
    std::string out;
    for (char ch : t) {
        if (ch == '-' && !out.empty() && out.back() == '-')
            out += ' ';
        out += ch;
    }
    if (!out.empty() && out.back() == '-')
        out += ' ';
    return out;
}

} // namespace

bool supported() { return true; }

std::string executable()
{
    uint32_t    size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buf(size, '\0');
    if (_NSGetExecutablePath(&buf[0], &size) != 0)
        return std::string();
    buf.resize(std::char_traits<char>::length(buf.c_str()));
    char real[PATH_MAX];
    return ::realpath(buf.c_str(), real) ? std::string(real) : buf;
}

bool enabled(const Entry& e)
{
    std::string text;
    return read_file(plist_path(), text) && text.find(program_arguments(e)) != std::string::npos;
}

bool set(bool on, const Entry& e, std::string* error)
{
    if (!on)
        return remove_file(plist_path(), error);
    const std::string text =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n<dict>\n"
        "    <!-- " + comment_text(xml(name_of(e))) + " -->\n"
        "    <key>Label</key>\n    <string>" + xml(id_of()) + "</string>\n" +
        program_arguments(e) +
        "    <key>RunAtLoad</key>\n    <true/>\n"
        "    <key>ProcessType</key>\n    <string>Interactive</string>\n"
        "</dict>\n</plist>\n";
    return write_file(plist_path(), text, error);
}

#else // Linux and the other freedesktop systems

namespace {

std::string entry_path()
{
    std::string base = env("XDG_CONFIG_HOME");
    if (base.empty())
        base = env("HOME") + "/.config";
    return base + "/autostart/" + id_of() + ".desktop";
}

// A value as the Desktop Entry spec's string type writes it: \\ \n \t \r, and
// \s for a leading space (one would be trimmed). Applied after an Exec= line's
// own quoting, so a backslash inside a quoted argument is four in the file.
std::string string_value(const std::string& v)
{
    std::string o;
    for (size_t i = 0; i < v.size(); ++i)
    {
        const char c = v[i];
        if (c == '\\')
            o += "\\\\";
        else if (c == '\n')
            o += "\\n";
        else if (c == '\t')
            o += "\\t";
        else if (c == '\r')
            o += "\\r";
        else if (c == ' ' && i == 0)
            o += "\\s";
        else
            o += c;
    }
    return o;
}

// One argument of an Exec= line (the Desktop Entry spec's quoting; the string
// escapes come on top, in exec_line).
std::string exec_arg(const std::string& a)
{
    if (!a.empty() && a.find_first_of(" \t\n\"'\\><~|&;$*?#()`%") == std::string::npos)
        return a;
    std::string o = "\"";
    for (char c : a)
    {
        if (c == '"' || c == '`' || c == '$' || c == '\\')
            o += '\\';
        if (c == '%')
            o += '%';
        o += c;
    }
    return o + "\"";
}

std::string exec_line(const Entry& e)
{
    std::string s = exec_arg(executable());
    for (const std::string& a : e.args)
        s += " " + exec_arg(a);
    return "Exec=" + string_value(s);
}

} // namespace

bool supported() { return true; }

std::string executable()
{
    // An AppImage runs from a mount that changes every launch: start the image.
    const std::string appimage = env("APPIMAGE");
    if (!appimage.empty())
        return appimage;
    char          buf[4096];
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0)
        return std::string();
    buf[n] = 0;
    return buf;
}

bool enabled(const Entry& e)
{
    std::string text;
    if (!read_file(entry_path(), text))
        return false;
    // Hidden=true is how a desktop's own startup settings switch an entry off.
    return text.find(exec_line(e) + "\n") != std::string::npos && text.find("\nHidden=true") == std::string::npos &&
           text.find("\nX-GNOME-Autostart-enabled=false") == std::string::npos;
}

bool set(bool on, const Entry& e, std::string* error)
{
    if (!on)
        return remove_file(entry_path(), error);
    std::string text = "[Desktop Entry]\nType=Application\nName=" + string_value(name_of(e)) + "\n";
    if (!e.comment.empty())
        text += "Comment=" + string_value(e.comment) + "\n";
    text += exec_line(e) + "\nX-GNOME-Autostart-enabled=true\nTerminal=false\n";
    return write_file(entry_path(), text, error);
}

#endif

} // namespace autostart
} // namespace dil
