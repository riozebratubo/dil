// What DILdbg needs from Linux or macOS -- see dildbg_platform.h.
#include "dil/debugger/src/dildbg_platform.h"

#include "dil/debugger/src/dildbg_text.h"

#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <crt_externs.h>
#include <mach-o/dyld.h>
#endif

namespace dildbg {

namespace {

// The first line a command prints, or "" when it fails or says nothing.
std::string first_line_of(const std::string& cmd)
{
    std::string out;
    if (FILE* p = popen(cmd.c_str(), "r"))
    {
        char buf[4096];
        if (fgets(buf, sizeof buf, p))
            out = buf;
        const int rc = pclose(p);
        if (rc != 0)
            out.clear();
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
        out.pop_back();
    return out;
}

std::string shell_quote(const std::string& s)
{
    std::string o = "'";
    for (char c : s)
    {
        if (c == '\'')
            o += "'\\''";
        else
            o += c;
    }
    return o + "'";
}

} // namespace

std::string pick_folder(const std::string& start_in)
{
#if defined(__APPLE__)
    std::string script = "POSIX path of (choose folder with prompt \"Open a DIL project folder\"";
    if (!start_in.empty())
        script += " default location (POSIX file \"" + start_in + "\")";
    script += ")";
    const std::string got = first_line_of("osascript -e " + shell_quote(script) + " 2>/dev/null");
    return got.empty() ? std::string() : norm_path(got);
#else
    // The desktop's own dialog: zenity (GNOME and most), else kdialog (KDE).
    const std::string from = start_in.empty() ? std::string() : start_in + "/";
    if (!find_program("zenity").empty())
    {
        const std::string got = first_line_of("zenity --file-selection --directory --title=" +
                                              shell_quote("Open a DIL project folder") +
                                              (from.empty() ? "" : " --filename=" + shell_quote(from)) + " 2>/dev/null");
        return got.empty() ? std::string() : norm_path(got);
    }
    if (!find_program("kdialog").empty())
    {
        const std::string got = first_line_of("kdialog --getexistingdirectory " +
                                              shell_quote(start_in.empty() ? std::string(".") : start_in) + " 2>/dev/null");
        return got.empty() ? std::string() : norm_path(got);
    }
    return std::string();
#endif
}

bool start_detached(const std::string& program, const std::vector<std::string>& args)
{
    // Twice forked, in a session of its own: the editor outlives DILdbg and
    // leaves no zombie behind.
    const pid_t first = fork();
    if (first < 0)
        return false;
    if (first == 0)
    {
        setsid();
        const pid_t second = fork();
        if (second != 0)
            _exit(second < 0 ? 1 : 0);
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(program.c_str()));
        for (const std::string& a : args)
            argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(program.c_str(), argv.data());
        _exit(127);
    }
    int status = 0;
    waitpid(first, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

std::string exe_dir()
{
#if defined(__APPLE__)
    char     buf[PATH_MAX * 2];
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) != 0)
        return std::string();
    char real[PATH_MAX];
    return parent_dir(norm_path(realpath(buf, real) ? real : buf));
#else
    char          buf[PATH_MAX];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0)
        return std::string();
    buf[n] = '\0';
    return parent_dir(norm_path(buf));
#endif
}

std::vector<std::string> command_line()
{
    std::vector<std::string> out;
#if defined(__APPLE__)
    const int    argc = *_NSGetArgc();
    char** const argv = *_NSGetArgv();
    for (int i = 1; i < argc; ++i)
        out.push_back(argv[i]);
#else
    if (FILE* f = fopen("/proc/self/cmdline", "rb"))
    {
        std::string all;
        char        buf[4096];
        size_t      n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            all.append(buf, n);
        fclose(f);
        size_t at = 0;
        bool   first = true;
        while (at < all.size())
        {
            const size_t end = all.find('\0', at);
            const std::string a = all.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (!first)
                out.push_back(a);
            first = false;
            if (end == std::string::npos)
                break;
            at = end + 1;
        }
    }
#endif
    return out;
}

std::string find_program(const std::string& name)
{
    if (name.find('/') != std::string::npos)
        return access(name.c_str(), X_OK) == 0 ? norm_path(name) : std::string();
    const char* path = getenv("PATH");
    std::string p    = path ? path : "/usr/bin:/bin";
    size_t      at   = 0;
    while (at <= p.size())
    {
        const size_t      colon = p.find(':', at);
        const std::string dir   = p.substr(at, colon == std::string::npos ? std::string::npos : colon - at);
        if (!dir.empty())
        {
            const std::string full = norm_path(dir) + "/" + name;
            struct stat st;
            if (stat(full.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(full.c_str(), X_OK) == 0)
                return full;
        }
        if (colon == std::string::npos)
            break;
        at = colon + 1;
    }
    return std::string();
}

} // namespace dildbg
