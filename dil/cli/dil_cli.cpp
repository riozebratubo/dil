// dil -- the command-line tool: starts an app, lists and installs DIL versions. README.md has its manual.
//
// A host tool like dilc: the standard library and nothing of DIL's runtime. What an app is made of lives
// in template/, read from the DIL checkout (or installed version) the tool works with; installing is
// dil-install.cmake's, through dil-install.ps1 / dil-install.sh.

#include "dil/dil_version.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <regex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <process.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

namespace fs = std::filesystem;

namespace {

// What went wrong, for the person at the prompt: main() prints it and exits with `code`.
struct Failure : std::runtime_error
{
    int code;
    explicit Failure(const std::string& what, int code_ = 1) : std::runtime_error(what), code(code_) {}
};

[[noreturn]] void usage_error(const std::string& what)
{
    throw Failure(what + "\nRun `dil --help` for the options.", 2);
}

#define DIL_CREATE_OPTIONS \
    "Options of --create:\n" \
    "  --add-db                        with a SQLite database: a .qry, and a screen that uses it\n" \
    "  --from-skeleton [<app folder>]  start from a copy of an app, renamed. With no folder:\n" \
    "                                  DIL's own skeleton (samples/appskeleton), with settings,\n" \
    "                                  themes and a database\n" \
    "  --name <title>                  the app's title (default: the folder's name)\n" \
    "  --id <id>                       its id, like org.example.myapp (default: com.example.<folder>)\n" \
    "  --dil <version>                 the DIL it builds with: local (the default: the checkout's own\n" \
    "                                  files), or a version like 1.0.0.7 or 1.0\n"

const char kCreateHelp[] =
    "dil --create <folder> [options]   start an app in a new folder, for every platform\n"
    "\n" DIL_CREATE_OPTIONS
    "\n"
    "  dil --create myapp\n"
    "  dil --create ../notes --name \"My Notes\" --id org.example.notes --add-db\n";

const char kHelp[] =
    "dil " DIL_VERSION_STRING " -- starts DIL apps, lists and installs DIL versions\n"
    "\n"
    "Commands:\n"
    "  --create <folder> [options]     start an app in a new folder, for every platform\n"
    "  --list                          the DIL versions installed on this machine\n"
    "  --install <version>             install a version from GitHub (1.0.0.7; 1.0 is the newest 1.0.x.x)\n"
    "  --install-local <version>       install the local checkout's files, as they are, as this version\n"
    "  --set-dil-root [<folder>]       keep DIL_ROOT set for you, to this DIL checkout: every DIL build then\n"
    "                                  uses it. With no folder: the one this program is in\n"
    "  --version, --help\n"
    "\n" DIL_CREATE_OPTIONS
    "\n"
    "Options of --install and --install-local:\n"
    "  --force                         replace the version when it is installed already\n"
    "\n"
    "Options of --create, --install and --install-local:\n"
    "  --dil-root <folder>             the DIL checkout to work with (default: DIL_ROOT, else the one\n"
    "                                  this program is in, else the nearest found going up from the\n"
    "                                  current folder to the root, in folders named dil too)\n";

// ---- small things -----------------------------------------------------------------------------------

std::string env(const char* name)
{
#ifdef _WIN32
    // Through the wide API: getenv's copy is in the code page the C runtime started with.
    const std::wstring wide(name, name + std::string(name).size());
    const DWORD        n = GetEnvironmentVariableW(wide.c_str(), nullptr, 0);
    if (n == 0)
        return {};
    std::wstring v(n, L'\0');
    v.resize(GetEnvironmentVariableW(wide.c_str(), v.data(), n));
    return fs::path(v).string();
#else
    const char* v = std::getenv(name);
    return v ? v : "";
#endif
}

bool is_file(const fs::path& p)
{
    std::error_code ec;
    return fs::is_regular_file(p, ec);
}

bool is_dir(const fs::path& p)
{
    std::error_code ec;
    return fs::is_directory(p, ec);
}

fs::path full(const fs::path& p)
{
    fs::path f = fs::absolute(p).lexically_normal();
    return f.has_filename() ? f : f.parent_path();   // "x/" is x
}

// A path as the person types one on this system.
std::string shown(const fs::path& p)
{
    return fs::path(p).make_preferred().string();
}

std::string read_file(const fs::path& p)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        throw Failure("could not read " + shown(p));
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void write_file(const fs::path& p, const std::string& text)
{
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(text.data(), (std::streamsize)text.size());
    out.close();
    if (!out)
        throw Failure("could not write " + shown(p));
}

std::string trimmed(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

std::vector<std::string> lines_of(const std::string& text)
{
    std::vector<std::string> out;
    size_t                   at = 0;
    while (at < text.size())
    {
        const size_t end = std::min(text.find('\n', at), text.size());
        out.push_back(trimmed(text.substr(at, end - at)));
        at = end + 1;
    }
    return out;
}

bool word_char(char c)
{
    return std::isalnum((unsigned char)c) || c == '_';
}

// Every `from` in `s` to `to`; with `whole_words`, only where no letter, digit or _ touches it.
std::string replaced(const std::string& s, const std::string& from, const std::string& to, bool whole_words = false)
{
    if (from.empty())
        return s;
    std::string out;
    size_t      at = 0;
    for (;;)
    {
        const size_t hit = s.find(from, at);
        if (hit == std::string::npos)
            return out + s.substr(at);
        const size_t end  = hit + from.size();
        const bool   word = (hit == 0 || !word_char(s[hit - 1])) && (end == s.size() || !word_char(s[end]));
        out += s.substr(at, hit - at);
        out += !whole_words || word ? to : from;
        at = end;
    }
}

// The folder a `<name>.txt` at or above `dir` names (dil-root.txt's format: the first line that is neither
// empty nor a # comment, relative to the file's own folder or full); empty when there is no such file.
fs::path folder_named_by(const char* file_name, fs::path dir)
{
    for (;; dir = dir.parent_path())
    {
        const fs::path f = dir / file_name;
        if (is_file(f))
        {
            for (const std::string& line : lines_of(read_file(f)))
                if (!line.empty() && line[0] != '#')
                    return full(dir / line);
            throw Failure(shown(f) + " names no folder");
        }
        if (dir == dir.parent_path())
            return {};
    }
}

// ---- the DIL checkout -------------------------------------------------------------------------------

fs::path this_program()
{
#if defined(_WIN32)
    std::wstring buf(32768, L'\0');
    buf.resize(GetModuleFileNameW(nullptr, buf.data(), (DWORD)buf.size()));
    return buf;
#elif defined(__APPLE__)
    uint32_t n = 0;
    _NSGetExecutablePath(nullptr, &n);
    std::string buf(n, '\0');
    _NSGetExecutablePath(buf.data(), &n);
    std::error_code ec;
    return fs::canonical(buf.c_str(), ec);   // through a link on PATH, to the checkout it is in
#else
    std::error_code ec;
    return fs::read_symlink("/proc/self/exe", ec);
#endif
}

// A checkout, or an installed version: what build.ps1 and find-dil.cmake take for one.
bool is_checkout(const fs::path& d)
{
    return is_file(d / "dil-use.cmake") && is_file(d / "dil" / "CMakeLists.txt");
}

// The nearest checkout that is `dir`, a folder above it, or a folder named dil in one of those, up to the
// root of the drive: find-dil.cmake's search, and the app's own build scripts'.
fs::path checkout_above(fs::path dir)
{
    for (; !dir.empty(); dir = dir.parent_path())
    {
        if (is_checkout(dir))
            return dir;
        if (is_checkout(dir / "dil"))
            return dir / "dil";
        if (dir == dir.parent_path())
            break;
    }
    return {};
}

// The checkout an app in `dir` builds with when nobody names one: the nearest dil-root.txt's, else the
// nearest there is. Empty when there is none.
fs::path checkout_for(const fs::path& dir)
{
    const fs::path named = folder_named_by("dil-root.txt", dir);
    return named.empty() ? checkout_above(dir) : is_checkout(named) ? named : fs::path();
}

fs::path find_checkout(const std::string& given)
{
    const std::string from_env = env("DIL_ROOT");
    const std::string named    = !given.empty() ? given : from_env;
    if (!named.empty())
    {
        const fs::path d = full(named);
        if (!is_checkout(d))
            throw Failure(std::string(given.empty() ? "DIL_ROOT" : "--dil-root") + " names " + shown(d) +
                          ", which is not a DIL checkout (no dil-use.cmake and dil/CMakeLists.txt in it)");
        return d;
    }
    fs::path d = checkout_above(this_program().parent_path());
    if (d.empty())
        d = checkout_for(fs::current_path());
    if (d.empty())
        throw Failure("no DIL checkout found: this program is not in one, and no folder from the current one up to "
                      "the root is one or has one in a folder named dil.\n"
                      "Name it with --dil-root <folder>, or in DIL_ROOT.");
    return d;
}

// ---- versions ---------------------------------------------------------------------------------------

const std::string kPart = "(0|[1-9][0-9]*)";

bool is_version(const std::string& v)
{
    static const std::regex re(kPart + "(\\." + kPart + "){2,3}");
    return std::regex_match(v, re);
}

// A version, or a prefix for the newest under it: 1, 1., 1.*, 1.2, ... (DIL_VERSIONS.md).
bool is_selector(const std::string& v)
{
    static const std::regex re(kPart + "(\\." + kPart + "){0,2}(\\.\\*?)?");
    return is_version(v) || std::regex_match(v, re);
}

fs::path dil_home()
{
    const std::string h = env("DIL_HOME");
    if (!h.empty())
    {
        if (!fs::path(h).is_absolute())
            throw Failure("DIL_HOME \"" + h + "\" is relative: give the folder DIL versions go in as a full path");
        return full(h);
    }
#ifdef _WIN32
    return "C:\\DIL";
#else
    return fs::path(env("HOME")) / ".dil";
#endif
}

// Part by part as numbers of any size, a missing build part counting as 0 (dil_version_compare).
bool older(const std::string& a, const std::string& b)
{
    const auto parts = [](const std::string& v) {
        std::vector<std::pair<size_t, std::string>> out;
        size_t                                      at = 0;
        while (at <= v.size())
        {
            const size_t end = std::min(v.find('.', at), v.size());
            out.emplace_back(end - at, v.substr(at, end - at));
            at = end + 1;
        }
        out.resize(4, { 1, "0" });
        return out;
    };
    return parts(a) < parts(b);
}

int list_versions()
{
    const fs::path           home = dil_home();
    std::vector<std::string> versions;
    std::error_code          ec;
    for (const auto& e : fs::directory_iterator(home, ec))
        if (e.is_directory() && is_version(e.path().filename().string()))
            versions.push_back(e.path().filename().string());
    std::sort(versions.begin(), versions.end(), older);
    if (versions.empty())
    {
        std::printf("no DIL versions installed in %s\n", shown(home).c_str());
        return 0;
    }
    std::printf("DIL versions in %s:\n", shown(home).c_str());
    for (const std::string& v : versions)
    {
        const fs::path mark = home / v / "installed.txt";
        if (!is_file(mark))
        {
            std::printf("  %-12s incomplete: installed again when next asked for\n", v.c_str());
            continue;
        }
        std::map<std::string, std::string> has;
        for (const std::string& line : lines_of(read_file(mark)))
            if (const size_t at = line.find(' '); at != std::string::npos)
                has[line.substr(0, at)] = line.substr(at + 1);
        std::string from = has["from"];
        if (has["source"] == "local")
            from = "the files of " + from + (has["changed"] == "yes" ? ", with uncommitted changes" : "");
        std::printf("  %-12s %s  %s  %s\n", v.c_str(), has["installed"].substr(0, 10).c_str(),
                    has["commit"].substr(0, 9).c_str(), from.c_str());
    }
    return 0;
}

// Runs a program with this one's console and waits: its exit code. `args[0]` is looked up on PATH.
int run(const std::vector<std::string>& args)
{
    std::fflush(stdout);
#ifdef _WIN32
    // _wspawnvp joins its arguments with spaces and quotes nothing. None here holds a quote or ends
    // in a backslash: a script's path, a version, switches.
    std::vector<std::wstring> wide;
    for (const std::string& a : args)
    {
        const std::wstring w = fs::path(a).wstring();
        wide.push_back(w.find(L' ') == std::wstring::npos ? w : L'"' + w + L'"');
    }
    std::vector<const wchar_t*> argv;
    for (const std::wstring& w : wide)
        argv.push_back(w.c_str());
    argv.push_back(nullptr);
    const intptr_t rc = _wspawnvp(_P_WAIT, argv[0], argv.data());
    if (rc == -1)
        throw Failure("could not run " + args[0]);
    return (int)rc;
#else
    const pid_t pid = fork();
    if (pid < 0)
        throw Failure("could not run " + args[0]);
    if (pid == 0)
    {
        std::vector<char*> argv;
        for (const std::string& a : args)
            argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        std::fprintf(stderr, "dil: could not run %s\n", argv[0]);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
    {
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
#endif
}

int install(const fs::path& root, const std::string& version, bool local, bool force)
{
#ifdef _WIN32
    const fs::path script = root / "dil-install.ps1";
    const char*    flag   = local ? "-Local" : "-GitHub";
#else
    const fs::path script = root / "dil-install.sh";
    const char*    flag   = local ? "--local" : "--github";
#endif
    if (!is_file(script) || read_file(script).find(local ? "-DLOCAL=ON" : "-DGITHUB=ON") == std::string::npos)
        throw Failure(shown(root) + " is a DIL from before `dil` could install with it; name a newer checkout "
                                    "with --dil-root");
#ifdef _WIN32
    std::vector<std::string> args = { "powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                                      shown(script),    version,      flag };
    if (force)
        args.push_back("-Force");
#else
    std::vector<std::string> args = { "bash", script.string(), version, flag };
    if (force)
        args.push_back("--force");
#endif
    return run(args);
}

// ---- DIL_ROOT, kept ---------------------------------------------------------------------------------

#ifdef _WIN32

// The user's own environment, as System Properties edits it. DIL_CLI_ENV_KEY: another registry key under
// HKEY_CURRENT_USER in its place, for the tests.
int set_dil_root(const fs::path& root)
{
    const std::string  other = env("DIL_CLI_ENV_KEY");
    const std::wstring key   = other.empty() ? L"Environment" : fs::path(other).wstring();
    const std::wstring value = fs::path(root).make_preferred().wstring();
    HKEY               h     = nullptr;
    LSTATUS rc = RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &h, nullptr);
    if (rc == ERROR_SUCCESS)
    {
        rc = RegSetValueExW(h, L"DIL_ROOT", 0, REG_SZ, (const BYTE*)value.c_str(),
                            (DWORD)((value.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(h);
    }
    if (rc != ERROR_SUCCESS)
        throw Failure("could not write DIL_ROOT to your environment variables (error " + std::to_string(rc) + ")");
    if (other.empty())
    {
        // Explorer takes it up now, and hands it to what it starts.
        DWORD_PTR ignored = 0;
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"Environment", SMTO_ABORTIFHUNG, 2000, &ignored);
    }
    std::printf("DIL_ROOT is %s, in your user environment variables\n", shown(root).c_str());
    std::printf("Terminals and programs already open keep the old value. In this one:\n"
                "  PowerShell  $env:DIL_ROOT = '%s'\n"
                "  cmd         set \"DIL_ROOT=%s\"\n",
                replaced(shown(root), "'", "''").c_str(), shown(root).c_str());
    return 0;
}

#else

const char kMark[] = "# set by dil --set-dil-root";

// `text` with `line` as its last, in place of the one an earlier run wrote.
std::string with_our_line(const std::string& text, const std::string& line)
{
    std::string out;
    for (size_t at = 0; at < text.size();)
    {
        const size_t      end = std::min(text.find('\n', at), text.size());
        const std::string one = text.substr(at, end - at);
        if (one.find(kMark) == std::string::npos)
            out += one + "\n";
        at = end + 1;
    }
    return out + line + " " + kMark + "\n";
}

// The files the shells read as they start: those of the login shell, made when missing, and of the others
// there are. On a Mac also the running session, for programs started from the Dock.
int set_dil_root(const fs::path& root)
{
    const fs::path home = env("HOME");
    if (home.empty())
        throw Failure("HOME is not set: there is no telling where your shell's files are");
    const std::string shell = fs::path(env("SHELL")).filename().string();
    // In single quotes nothing is special but the quote itself.
    const std::string sh_line   = "export DIL_ROOT='" + replaced(root.string(), "'", "'\\''") + "'";
    const std::string fish_line = "set -gx DIL_ROOT '" + replaced(replaced(root.string(), "\\", "\\\\"), "'", "\\'") + "'";

    std::vector<fs::path> files;
    const auto            add = [&](const char* name, bool always) {
        if (always || is_file(home / name))
            files.push_back(home / name);
    };
#ifdef __APPLE__
    add(".zshenv", shell == "zsh" || shell.empty());
    add(".bash_profile", shell == "bash");   // Terminal's shells are login ones
    add(".bashrc", false);
#else
    add(".profile", true);                   // the desktop session, on most systems
    add(".bash_profile", false);             // bash reads it in place of .profile
    add(".bashrc", shell == "bash" || shell.empty());
    add(".zshenv", shell == "zsh");
#endif
    const fs::path fish = home / ".config" / "fish";
    if (shell == "fish" || is_dir(fish))
        files.push_back(fish / "conf.d" / "dil.fish");

    std::printf("DIL_ROOT is %s, in:\n", root.c_str());
    for (const fs::path& f : files)
    {
        const std::string had = is_file(f) ? read_file(f) : "";
        const std::string now = with_our_line(had, f.extension() == ".fish" ? fish_line : sh_line);
        if (now != had)
            write_file(f, now);
        std::printf("  %s\n", f.c_str());
    }
#ifdef __APPLE__
    if (run({ "launchctl", "setenv", "DIL_ROOT", root.string() }) != 0)
        std::printf("(launchctl refused it: programs started from the Dock do not have it)\n");
#endif
    std::printf("Terminals already open keep the old value. In this one:\n  %s\n", (shell == "fish" ? fish_line : sh_line).c_str());
    return 0;
}

#endif

// The checkout --set-dil-root names: the folder given, else the one this program is in. Not DIL_ROOT's,
// which is what is being replaced.
fs::path checkout_to_set(const std::string& given)
{
    if (!given.empty())
    {
        const fs::path d = full(given);
        if (!is_checkout(d))
            throw Failure(shown(d) + " is not a DIL checkout (no dil-use.cmake and dil/CMakeLists.txt in it); "
                                     "DIL_ROOT was left as it is");
        return d;
    }
    const fs::path d = checkout_above(this_program().parent_path());
    if (d.empty())
        usage_error("--set-dil-root: this program is not in a DIL checkout; give the folder of one");
    return d;
}

// ---- starting an app --------------------------------------------------------------------------------

struct App
{
    fs::path    dir;
    std::string slug;    // letters and digits: the exe's name, the last part of the id
    std::string title;
    std::string id;
    std::string dil = "local";
};

// Words no compiler or packager takes as a name: the slug is a part of a Java package, and with
// --from-skeleton it can become a C++ namespace.
bool reserved(const std::string& w)
{
    static const char* const words[] = {
        "abstract", "and",       "assert",  "auto",     "bool",     "boolean",   "break",    "byte",       "case",
        "catch",    "char",      "class",   "const",    "continue", "default",   "delete",   "do",         "double",
        "else",     "enum",      "export",  "extends",  "extern",   "false",     "final",    "finally",    "float",
        "for",      "friend",    "goto",    "if",       "implements", "import",  "inline",   "instanceof", "int",
        "interface", "long",     "main",    "mutable",  "namespace", "native",   "new",      "not",        "null",
        "operator", "or",        "package", "private",  "protected", "public",   "register", "return",     "short",
        "signed",   "sizeof",    "static",  "std",      "struct",   "super",     "switch",   "synchronized", "template",
        "this",     "throw",     "throws",  "transient", "true",    "try",       "typedef",  "union",      "unsigned",
        "using",    "virtual",   "void",    "volatile", "while",    "xor",       "dil",      "ui",         "qry",
    };
    return std::any_of(std::begin(words), std::end(words), [&](const char* k) { return w == k; });
}

// What the app is called, worked out from the folder and the options, or why it cannot be.
App plan_app(const std::string& folder, const std::string& title, const std::string& id, const std::string& dil)
{
    App app;
    app.dir = full(folder);
    const std::string name = app.dir.filename().string();
    for (char c : name)
        if (std::isalnum((unsigned char)c) && (unsigned char)c < 128)
            app.slug += (char)std::tolower((unsigned char)c);
        else if (c != '-' && c != '_' && c != ' ')
            usage_error("\"" + name + "\": an app's folder is named with letters, digits, - and _ (--name takes any title)");
    if (app.slug.empty() || std::isdigit((unsigned char)app.slug[0]))
        usage_error("\"" + name + "\": an app's folder starts with a letter");
    if (reserved(app.slug))
        usage_error("\"" + app.slug + "\" means something to a compiler the app is built with: name the folder something else");

    app.title = trimmed(title);
    if (app.title.empty())
    {
        app.title    = name;
        app.title[0] = (char)std::toupper((unsigned char)app.title[0]);
    }
    // It goes into JSON, XML, .dil and CMake text: what would need writing differently in each is refused.
    for (char c : app.title)
        if ((unsigned char)c < 32 || std::string("\"\\<>&{}$;@").find(c) != std::string::npos)
            usage_error("--name \"" + app.title + "\": not with quotes, backslashes or any of < > & { } $ ; @");

    app.id = id.empty() ? "com.example." + app.slug : id;
    static const std::regex id_re("[a-z][a-z0-9]*(\\.[a-z][a-z0-9]*)+");
    if (!std::regex_match(app.id, id_re))
        usage_error("--id \"" + app.id + "\": two or more words joined by dots, each a small letter and then small "
                    "letters and digits, like org.example.myapp (Android and Apple both take that)");
    for (size_t at = 0; at < app.id.size();)
    {
        const size_t      end  = std::min(app.id.find('.', at), app.id.size());
        const std::string word = app.id.substr(at, end - at);
        if (word != "dil" && reserved(word))
            usage_error("--id \"" + app.id + "\": Android does not take \"" + word + "\" in a package name");
        at = end + 1;
    }

    if (dil != "local" && !is_selector(dil))
        usage_error("--dil \"" + dil + "\": local, or a version like 1.0.0.7 or 1.0 (DIL_VERSIONS.md)");
    app.dil = dil;
    return app;
}

using Files = std::map<fs::path, std::string>;   // relative path -> bytes

// template/<set>'s files over what is there already, ".in" off their names and the @WORDS@ filled in.
void add_template(Files& files, const fs::path& root, const char* set, const App& app)
{
    const fs::path dir = root / "dil" / "cli" / "template" / set;
    if (!is_dir(dir))
        throw Failure(shown(root) + " has no app template (" + shown(dir) + "): it is a DIL from before `dil --create`");
    for (const auto& e : fs::recursive_directory_iterator(dir))
    {
        if (!e.is_regular_file())
            continue;
        std::string text = read_file(e.path());
        text             = replaced(text, "@SLUG@", app.slug);
        text             = replaced(text, "@TITLE@", app.title);
        text             = replaced(text, "@ID@", app.id);
        text             = replaced(text, "@DIL@", app.dil);
        files[fs::relative(e.path(), dir).replace_extension()] = text;
    }
}

// A string value of a flat JSON manifest, "" without one. Enough for name, id and dil.
std::string json_string(const std::string& json, const std::string& key)
{
    std::smatch m;
    return std::regex_search(json, m, std::regex("\"" + key + "\"\\s*:\\s*\"([^\"\\\\]*)\"")) ? m[1].str() : "";
}

// A copy of the app in `from`, under the new app's names, built with find-dil.cmake beside it.
Files copy_skeleton(const fs::path& from, const App& app)
{
    if (!is_file(from / "CMakeLists.txt") ||
        !std::regex_search(read_file(from / "CMakeLists.txt"), std::regex("\\bdil_(android_)?app\\s*\\(")))
        throw Failure(shown(from) + " is not a DIL app (no CMakeLists.txt that calls dil_app())");

    Files files;
    for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator(); ++it)
    {
        const std::string name = it->path().filename().string();
        if (it->is_directory())
        {
            // What a build or a session left, and the app's own tools, which name its paths.
            static const char* const skip[] = { ".git", ".vs", ".vscode", "build", "out", "tools", "chats" };
            if (it.depth() == 0 && std::any_of(std::begin(skip), std::end(skip), [&](const char* s) { return name == s; }))
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file() ||
            (it.depth() == 0 && (name == "README.md" || name == "dil-root.txt" || name == "find-dil.cmake")))
            continue;
        files[fs::relative(it->path(), from)] = read_file(it->path());
    }

    // What it is called now, as its manifests say.
    std::vector<std::string> ids, names;
    const auto               note = [](std::vector<std::string>& to, const std::string& v) {
        if (!v.empty() && std::find(to.begin(), to.end(), v) == to.end())
            to.push_back(v);
    };
    const std::string old_slug = from.filename().string();
    for (const auto& [path, text] : files)
    {
        const std::string name = path.string();
        if (path.extension() == ".json" && name.find("Manifest") != std::string::npos && !path.has_parent_path())
        {
            note(names, json_string(text, "name"));
            for (const char* key : { "id", "bundle_id" })
                if (const std::string v = json_string(text, key); v.find('.') != std::string::npos)
                    note(ids, v);
        }
        std::smatch m;
        if (path == "AndroidManifest.xml")
        {
            if (std::regex_search(text, m, std::regex("\\bpackage\\s*=\\s*\"([^\"]+)\"")))
                note(ids, m[1]);
            if (std::regex_search(text, m, std::regex("\\bandroid:label\\s*=\\s*\"([^\"@]+)\"")))
                note(names, m[1]);
        }
    }
    const auto longer = [](const std::string& a, const std::string& b) { return a.size() > b.size(); };
    std::stable_sort(ids.begin(), ids.end(), longer);
    std::stable_sort(names.begin(), names.end(), longer);

    Files out;
    for (auto& [path, text] : files)
    {
        const fs::path to = replaced(path.generic_string(), old_slug, app.slug, true);
        if (text.find('\0') != std::string::npos)
        {
            out[to] = std::move(text);   // a picture, a font
            continue;
        }
        // Through marks, so a new name that holds an old one is not replaced again.
        for (const std::string& v : ids)
            text = replaced(text, v, "\x01", true);
        for (const std::string& v : names)
        {
            // A title of one word ("Notes") can be a component's or a class's name too: only where it is a
            // whole string, or in a manifest.
            const std::string ext = path.extension().string();
            if (v.find(' ') != std::string::npos || ext == ".json" || ext == ".xml")
                text = replaced(text, v, "\x02", true);
            else
                text = replaced(text, "\"" + v + "\"", "\"\x02\"");
        }
        text = replaced(text, old_slug, app.slug, true);
        text = replaced(text, "\x01", app.id);
        text = replaced(text, "\x02", app.title);
        out[to] = std::move(text);
    }

    // Which DIL: find-dil.cmake beside it, whatever the original's own way to one was.
    std::string& cmake = out["CMakeLists.txt"];
    const std::string find = "include(${CMAKE_CURRENT_SOURCE_DIR}/find-dil.cmake)";
    cmake = std::regex_replace(cmake, std::regex("find_file\\(\\s*FIND_DIL\\b[^)]*\\)\\s*include\\(\\$\\{FIND_DIL\\}\\)"),
                               replaced(find, "$", "$$"));
    cmake = std::regex_replace(cmake, std::regex("include\\([^)\\n]*/(find-dil|dil-use)\\.cmake\"?\\)"),
                               replaced(find, "$", "$$"));
    cmake = std::regex_replace(cmake, std::regex("include\\([^)\\n]*/\\.\\./dil/CMakeLists\\.txt\"?\\)"),
                               "include($${DIL_DIR}/CMakeLists.txt)");
    if (cmake.find(find) == std::string::npos)
    {
        std::smatch m;
        if (!std::regex_search(cmake, m, std::regex("(^|\\n)project\\(")))
            throw Failure(shown(from / "CMakeLists.txt") + " has no project() line");
        cmake.insert((size_t)m.position(0) + (size_t)m.length(1), find + "\n");
    }
    // The build scripts take an app's name from this line, else from its folder.
    cmake = std::regex_replace(cmake, std::regex("(^|\\n)[ \\t]*set\\(\\s*DIL_APP_NAME\\b[^)]*\\)[^\\n]*"), "");

    if (const auto it = out.find("Manifest.json"); it != out.end())
    {
        std::string& json = it->second;
        const std::regex dil_re("(\"dil\"\\s*:\\s*)\"[^\"]*\"");
        if (std::regex_search(json, dil_re))
            json = std::regex_replace(json, dil_re, "$1\"" + app.dil + "\"");
        else if (const size_t at = json.find('{'); at != std::string::npos)
            json.insert(at + 1, "\n  \"dil\": \"" + app.dil + "\",");
    }
    return out;
}

// The folder --from-skeleton copies when it names none: DIL_SKELETON's or a dil-skeleton.txt's, for who
// has one of their own, else the checkout's.
fs::path default_skeleton(const fs::path& root)
{
    const std::string e = env("DIL_SKELETON");
    fs::path          d = !e.empty() ? full(e) : folder_named_by("dil-skeleton.txt", fs::current_path());
    if (d.empty())
        d = folder_named_by("dil-skeleton.txt", root);
    return d.empty() ? root / "samples" / "appskeleton" : d;
}

int create(const fs::path& root, const App& app, bool db, bool skeleton, const std::string& skeleton_dir)
{
    std::error_code ec;
    if (fs::exists(app.dir, ec) && !(is_dir(app.dir) && fs::is_empty(app.dir, ec)))
        throw Failure(shown(app.dir) + " exists already and is not an empty folder; nothing was written");

    Files files;
    add_template(files, root, "common", app);
    if (skeleton)
    {
        const fs::path from = skeleton_dir.empty() ? default_skeleton(root) : full(skeleton_dir);
        if (app.dir == from || app.dir.string().find(from.string() + (char)fs::path::preferred_separator) == 0)
            throw Failure("the new app's folder is inside the skeleton's (" + shown(from) + ")");
        Files copy = copy_skeleton(from, app);
        if (db && !std::regex_search(copy["CMakeLists.txt"], std::regex("\\n[^#\\n]*\\b(QUERIES|SQL)\\b")))
            throw Failure("--add-db goes with the built-in template: " + shown(from) +
                          " has no database of its own to start from");
        if (db)
            std::printf("--add-db: the skeleton has a database already, which the app keeps\n");
        for (auto& [path, text] : copy)
            files[path] = std::move(text);
    }
    else
    {
        add_template(files, root, "app", app);
        if (db)
            add_template(files, root, "db", app);
    }
    if (app.dir.filename().string() != app.slug)
    {
        std::string& cmake = files["CMakeLists.txt"];
        std::smatch  m;
        std::regex_search(cmake, m, std::regex("(^|\\n)project\\("));
        cmake.insert((size_t)m.position(0) + (size_t)m.length(1),
                     "# the name the build scripts give its files: without this line, the folder's\n"
                     "set(DIL_APP_NAME " + app.slug + ")\n");
    }
    files["find-dil.cmake"] = read_file(root / "find-dil.cmake");
    // Said only when the app would not find this checkout by looking up from its folder.
    const fs::path finds = checkout_for(app.dir);
    if (finds.empty() || !fs::equivalent(finds, root, ec))
        files["dil-root.txt"] = "# Where DIL is on this machine: the checkout this app builds with (DIL's BUILD.md, \"Which DIL\n"
                            "# builds an app\"). Not for git: .gitignore leaves it out.\n" + shown(root) + "\n";

    for (const auto& [path, text] : files)
        write_file(app.dir / path, text);
#ifndef _WIN32
    fs::permissions(app.dir / "build.sh", fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add);
#endif

    std::printf("%s (%s): %zu files in %s\n\n", app.title.c_str(), app.id.c_str(), files.size(), shown(app.dir).c_str());
    std::printf("  DIL        %s\n", app.dil == "local" ? (shown(root) + ", its own files").c_str() : app.dil.c_str());
#ifdef _WIN32
    std::printf("  build      .\\build.ps1                          everything this machine can build\n"
                "             .\\build.ps1 -Platform windows -Run   a Windows program, started\n"
                "             .\\build.ps1 -Install                 an APK, on the attached phone\n"
                "  elsewhere  ./build.sh (Linux, macOS, iOS, Android)\n");
#else
    std::printf("  build      ./build.sh                 everything this machine can build\n"
                "             ./build.sh --platform %s --run\n"
                "             ./build.sh --install       an APK, on the attached phone\n"
                "  elsewhere  .\\build.ps1 (Windows, Android)\n",
#ifdef __APPLE__
                "macos"
#else
                "linux"
#endif
    );
#endif
    return 0;
}

// ---- the command line -------------------------------------------------------------------------------

int dil_main(const std::vector<std::string>& args)
{
    std::string command, value, title, id, dil = "local", root, skeleton_dir;
    bool        db = false, skeleton = false, force = false;
    std::string create_only, install_only;   // an option given that belongs to one command

    if (args.empty())
    {
        std::fputs(kHelp, stdout);
        return 0;
    }
    for (size_t i = 0; i < args.size(); ++i)
    {
        const std::string& a    = args[i];
        const bool         more = i + 1 < args.size() && args[i + 1].rfind("--", 0) != 0;
        const auto         next = [&](const char* what) -> const std::string& {
            if (!more || args[i + 1].empty())
                usage_error(a + " needs " + what);
            return args[++i];
        };
        const auto is_command = [&] {
            if (!command.empty())
                usage_error(command + " and " + a + " are two commands: one at a time");
            command = a;
        };
        if (a == "--help" || a == "-h")
        {
            std::fputs(command == "--create" ? kCreateHelp : kHelp, stdout);
            return 0;
        }
        else if (a == "--version")
        {
            std::printf("dil %s\n", DIL_VERSION_STRING);
            return 0;
        }
        else if (a == "--create")
        {
            is_command();
            if (!more && (i + 1 == args.size() || (args[i + 1] != "--help" && args[i + 1] != "-h")))
                throw Failure(std::string("--create needs the new app's folder\n\n") + kCreateHelp, 2);
            if (more)
                value = next("the new app's folder");
        }
        else if (a == "--install" || a == "--install-local")
        {
            is_command();
            value = next("a version, like 1.0.0.7");
        }
        else if (a == "--list")
            is_command();
        else if (a == "--set-dil-root" || a == "-set-dil-root")
        {
            is_command();
            if (more)
                value = args[++i];
        }
        else if (a == "--add-db")
            db = true, create_only = a;
        else if (a == "--from-skeleton")
        {
            skeleton = true, create_only = a;
            if (more)
                skeleton_dir = args[++i];
        }
        else if (a == "--name")
            create_only = a, title = next("the app's title");
        else if (a == "--id")
            create_only = a, id = next("the app's id");
        else if (a == "--dil")
            create_only = a, dil = next("local or a version");
        else if (a == "--force")
            force = true, install_only = a;
        else if (a == "--dil-root")
            root = next("a folder");
        else
            usage_error("unknown option " + a);
    }

    if (command.empty())
        usage_error("nothing to do: give --create, --list, --install, --install-local or --set-dil-root");
    if (!create_only.empty() && command != "--create")
        usage_error(create_only + " goes with --create <folder>");
    if (!install_only.empty() && command != "--install" && command != "--install-local")
        usage_error(install_only + " goes with --install and --install-local");

    if (command == "--list")
        return list_versions();
    if (command == "--set-dil-root" || command == "-set-dil-root")
    {
        if (!root.empty())
            usage_error("--set-dil-root takes the folder itself: dil --set-dil-root " + root);
        return set_dil_root(checkout_to_set(value));
    }
    if (command == "--create")
    {
        const App app = plan_app(value, title, id, dil);
        return create(find_checkout(root), app, db, skeleton, skeleton_dir);
    }
    const bool local = command == "--install-local";
    if (local ? !is_version(value) : !is_selector(value))
        usage_error(command + " \"" + value + "\": a version is three or four numbers, like 1.0.0 or 1.0.0.7" +
                    (local ? "" : " (or 1.0, for the newest 1.0.x.x)"));
    return install(find_checkout(root), value, local, force);
}

} // namespace

int main(int argc, char** argv)
{
    // (argv is UTF-8 on Windows too: dilc's manifest)
#ifdef _WIN32
    const UINT console = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
#endif
    int code = 1;
    try
    {
        code = dil_main(std::vector<std::string>(argv + 1, argv + argc));
    }
    catch (const Failure& f)
    {
        std::fflush(stdout);
        std::fprintf(stderr, "dil: %s\n", f.what());
        code = f.code;
    }
    catch (const std::exception& e)
    {
        std::fflush(stdout);
        std::fprintf(stderr, "dil: %s\n", e.what());
    }
    std::fflush(stdout);
#ifdef _WIN32
    if (console)
        SetConsoleOutputCP(console);
#endif
    return code;
}
