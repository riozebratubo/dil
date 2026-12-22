// dil::process -- see dil_process.h.
//
// One shape on every desktop: a thread per output pipe reads chunks and posts
// them to the frame thread; a writer thread feeds standard input from a queue;
// a waiter thread joins the two readers (so every byte is delivered first),
// waits for the program and posts its exit -- giving the readers a moment
// after it to drain the pipes, then stopping them, since a program's own child
// may hold a pipe open for long after the program is gone (cmd's `start /b`,
// a daemon). All four hold the shared State, so
// it outlives the last handle for as long as they run; the handle's Owner,
// when the last copy goes, kills the program and stops callbacks.
//
// Windows: CreateProcessW with anonymous pipes, the child given exactly its
// three handles (PROC_THREAD_ATTRIBUTE_HANDLE_LIST, so two children started at
// once never hold each other's pipes open), in a kill-on-close job.
// POSIX (Linux, macOS -- compile owed off Windows): fork + execve with the
// program looked up on PATH beforehand, an exec-error pipe for a program that
// will not start, and PR_SET_PDEATHSIG on Linux. Every pipe end is
// close-on-exec from birth (pipe2 where there is one, and the spawn lock), so a
// program started at the same moment on another thread never inherits this
// one's pipes; and kill() and the reap share a lock, so a kill can never reach
// a pid the system has already handed to another process.
#include "dil/process/dil_process.h"

#include "dil/runtime/dil_after.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cwchar>
#include <deque>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/prctl.h>
#endif
extern char** environ;
#endif

namespace dil {
namespace process {

//-----------------------------------------------------------------------------
// The command line, Windows' rules (also what split/join offer everywhere)
//-----------------------------------------------------------------------------

namespace {

// `quote_from`: the arguments from this index on are quoted whatever they
// hold -- for cmd.exe, where a bare `&`, `|`, `<`, `>` or `^` is its own.
std::string join_quoted(const std::vector<std::string>& argv, size_t quote_from)
{
    // The quoting CommandLineToArgvW and the CRT both undo: quotes around an
    // argument with a space, tab or quote (or none at all); a quote inside
    // escaped; backslashes doubled only where a quote follows them.
    std::string out;
    for (size_t i = 0; i < argv.size(); ++i)
    {
        const std::string& a = argv[i];
        if (i)
            out += ' ';
        if (i < quote_from && !a.empty() && a.find_first_of(" \t\n\v\"") == std::string::npos)
        {
            out += a;
            continue;
        }
        out += '"';
        size_t slashes = 0;
        for (char c : a)
        {
            if (c == '\\')
            {
                ++slashes;
                continue;
            }
            if (c == '"')
                out.append(slashes * 2 + 1, '\\');
            else
                out.append(slashes, '\\');
            slashes = 0;
            out += c;
        }
        out.append(slashes * 2, '\\');
        out += '"';
    }
    return out;
}

} // namespace

std::string join_command_line(const std::vector<std::string>& argv)
{
    return join_quoted(argv, argv.size());
}

std::vector<std::string> split_command_line(const std::string& line)
{
    std::vector<std::string> out;
    size_t i = 0;
    const size_t n = line.size();
    while (i < n)
    {
        while (i < n && (line[i] == ' ' || line[i] == '\t'))
            ++i;
        if (i >= n)
            break;
        std::string a;
        bool        quoted = false;
        while (i < n && (quoted || (line[i] != ' ' && line[i] != '\t')))
        {
            size_t slashes = 0;
            while (i < n && line[i] == '\\')
            {
                ++slashes;
                ++i;
            }
            if (i < n && line[i] == '"')
            {
                a.append(slashes / 2, '\\');
                if (slashes % 2)
                {
                    a += '"';
                    ++i;
                }
                else if (quoted && i + 1 < n && line[i + 1] == '"')
                {
                    a += '"';   // "" inside quotes is a quote
                    i += 2;
                }
                else
                {
                    quoted = !quoted;
                    ++i;
                }
                continue;
            }
            a.append(slashes, '\\');
            if (i < n && (quoted || (line[i] != ' ' && line[i] != '\t')))
                a += line[i++];
        }
        out.push_back(std::move(a));
    }
    return out;
}

//-----------------------------------------------------------------------------
// The shared state
//-----------------------------------------------------------------------------

struct Process::State
{
    // Set at start, read anywhere.
    std::string error;
    int         pid = 0;

    // Frame thread only.
    std::function<void(const std::string&)> on_out, on_err;
    std::function<void(int)>                on_exit;
    bool running   = false;
    int  exit_code = -1;

    // False once the last handle has gone: what is still posted is dropped.
    std::atomic<bool> alive{ true };

    // detach(): the last handle's going does not kill it.
    std::atomic<bool> detached{ false };

    // Set by the waiter the moment the program has exited (before on_exit is
    // posted): what wait_for_exit() waits on.
    std::mutex              exit_m;
    std::condition_variable exit_cv;
    bool                    exited = false;

    // run()'s: when set (before the readers start), output and the exit are
    // handed over on the reader and waiter threads, not posted to the frame
    // thread. Cleared by detach() under direct_m.
    std::mutex                                    direct_m;
    std::function<void(bool, const std::string&)> direct_out;
    std::function<void(int)>                      direct_exit;

    // The readers still running, counted down as each ends. Once the program
    // has exited the waiter gives them kDrainMs, then stops them.
    std::mutex              rm;
    std::condition_variable rcv;
    int                     readers      = 0;
    std::atomic<bool>       stop_readers{ false };

    // POSIX: kill() and the reap under one lock -- after the reap, the pid
    // may already belong to another process.
    std::mutex kill_m;
    bool       reaped = false;

    // The writer's queue.
    std::mutex              wm;
    std::condition_variable wcv;
    std::deque<std::string> wq;
    bool                    w_close = false;   // close once drained
    bool                    w_open  = true;    // the pipe is still open

#if defined(_WIN32)
    HANDLE proc   = nullptr;
    HANDLE job    = nullptr;
    HANDLE in_w   = nullptr;   // ours: the program's stdin
    HANDLE out_r  = nullptr;
    HANDLE err_r  = nullptr;
#else
    int in_w  = -1;
    int out_r = -1;
    int err_r = -1;
#endif

    ~State()
    {
#if defined(_WIN32)
        if (proc) ::CloseHandle(proc);
        if (job) ::CloseHandle(job);
#endif
    }
};

namespace {
void kill_now(Process::State& st);
}

// Kills on the last copy's way out.
struct Process::Owner
{
    std::shared_ptr<State> st;

    ~Owner()
    {
        if (!st)
            return;
        st->alive = false;
        st->on_out = nullptr;
        st->on_err = nullptr;
        st->on_exit = nullptr;
        if (st->running && !st->detached)
            kill_now(*st);
        {
            std::lock_guard<std::mutex> lk(st->wm);
            st->wq.clear();
            st->w_close = true;
        }
        st->wcv.notify_all();
    }
};

namespace {

const std::string kNoError;

// How long the readers may go on after the program has exited, for what it
// wrote last, before a pipe still held open (by a program it started) is
// given up on.
constexpr int kDrainMs = 250;

void reader_done(Process::State& st)
{
    {
        std::lock_guard<std::mutex> lk(st.rm);
        --st.readers;
    }
    st.rcv.notify_all();
}

// After the program's exit: kDrainMs for the readers, then `stop` until they
// are gone. True when they ended on their own.
bool drain_readers(Process::State& st, void (*stop)(void*), void* ctx)
{
    std::unique_lock<std::mutex> lk(st.rm);
    if (st.rcv.wait_for(lk, std::chrono::milliseconds(kDrainMs), [&] { return st.readers == 0; }))
        return true;
    st.stop_readers = true;
    while (st.readers > 0)
    {
        lk.unlock();
        stop(ctx);
        lk.lock();
        st.rcv.wait_for(lk, std::chrono::milliseconds(50), [&] { return st.readers == 0; });
    }
    return false;
}

// True when run() took it (direct delivery); what a detached program writes
// is dropped here too.
bool deliver_direct(Process::State& st, bool err, const std::string& chunk)
{
    if (st.detached)
        return true;
    std::lock_guard<std::mutex> lk(st.direct_m);
    if (!st.direct_out)
        return false;
    st.direct_out(err, chunk);
    return true;
}

void deliver(const std::shared_ptr<Process::State>& st, bool err, std::string chunk)
{
    if (deliver_direct(*st, err, chunk))
        return;
    dil::post([st, err, chunk = std::move(chunk)] {
        if (!st->alive)
            return;
        const auto& fn = err ? st->on_err : st->on_out;
        if (fn)
            fn(chunk);
    });
}

void deliver_exit(const std::shared_ptr<Process::State>& st, int code)
{
    // Nothing reads its input any more: what is queued is dropped and the
    // writer thread ends now, not when the last handle goes (a Process {}
    // keeps its handle until the next start). write() is false from here.
    {
        std::lock_guard<std::mutex> lk(st->wm);
        st->wq.clear();
        st->w_close = true;
        st->w_open  = false;
    }
    st->wcv.notify_all();
    {
        std::lock_guard<std::mutex> lk(st->exit_m);
        st->exited = true;
    }
    st->exit_cv.notify_all();
    {
        std::lock_guard<std::mutex> lk(st->direct_m);
        if (st->direct_exit)
        {
            st->running   = false;
            st->exit_code = code;
            st->direct_exit(code);
            return;
        }
    }
    dil::post([st, code] {
        st->running   = false;
        st->exit_code = code;
        if (st->alive && st->on_exit)
        {
            auto fn = st->on_exit;   // the callback may drop the handle
            fn(code);
        }
    });
}

#if defined(_WIN32)

std::wstring wide(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const std::wstring& w)
{
    if (w.empty())
        return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

std::string last_error_text(DWORD code)
{
    wchar_t* buf = nullptr;
    ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                     nullptr, code, 0, (LPWSTR)&buf, 0, nullptr);
    std::string s = buf ? narrow(buf) : "error " + std::to_string((unsigned)code);
    if (buf)
        ::LocalFree(buf);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == '.'))
        s.pop_back();
    return s;
}

// A bare program name as a full path, looked for where CreateProcessW would
// look -- this exe's folder, the system folders, then PATH -- but never in the
// current directory, which CreateProcessW tries second: a same-named program
// left in whatever folder this process stands in would run instead (review
// 2026-11-20b). ".exe" is added to a name without an extension, as
// CreateProcessW does. "" when there is none.
std::string search_program(const std::string& name)
{
    std::wstring file = wide(name);
    if (name.find('.') == std::string::npos)
        file += L".exe";
    std::vector<std::wstring> dirs;
    {
        std::wstring exe(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD n = ::GetModuleFileNameW(nullptr, &exe[0], (DWORD)exe.size());
            if (n == 0)
                break;
            if (n < exe.size())
            {
                exe.resize(n);
                const size_t cut = exe.find_last_of(L"\\/");
                if (cut != std::wstring::npos)
                    dirs.push_back(exe.substr(0, cut));
                break;
            }
            exe.resize(exe.size() * 2);
        }
    }
    wchar_t sys[MAX_PATH];
    if (const UINT n = ::GetSystemDirectoryW(sys, MAX_PATH); n && n < MAX_PATH)
        dirs.emplace_back(sys, n);
    if (const UINT n = ::GetWindowsDirectoryW(sys, MAX_PATH); n && n < MAX_PATH)
        dirs.emplace_back(sys, n);
    if (const DWORD need = ::GetEnvironmentVariableW(L"PATH", nullptr, 0))
    {
        std::wstring path((size_t)need, L'\0');
        const DWORD  got = ::GetEnvironmentVariableW(L"PATH", &path[0], need);
        path.resize(got < need ? got : 0);
        size_t at = 0;
        while (at <= path.size())
        {
            size_t       semi = path.find(L';', at);
            std::wstring dir  = path.substr(at, semi == std::wstring::npos ? std::wstring::npos : semi - at);
            if (dir.size() >= 2 && dir.front() == L'"' && dir.back() == L'"')
                dir = dir.substr(1, dir.size() - 2);
            // A relative entry (".", "bin") is the current directory again.
            if (dir.size() >= 3 && ((dir[1] == L':' && (dir[2] == L'\\' || dir[2] == L'/')) ||
                                    (dir[0] == L'\\' && dir[1] == L'\\')))
                dirs.push_back(dir);
            if (semi == std::wstring::npos)
                break;
            at = semi + 1;
        }
    }
    for (std::wstring d : dirs)
    {
        while (!d.empty() && (d.back() == L'\\' || d.back() == L'/'))
            d.pop_back();
        const std::wstring full = d + L"\\" + file;
        const DWORD        a    = ::GetFileAttributesW(full.c_str());
        if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY))
            return narrow(full);
    }
    return std::string();
}

// The inherited environment with the changes made, as CreateProcessW's block:
// NAME=value\0 ... \0, names compared without case, sorted as Windows wants.
std::wstring env_block(const std::vector<std::pair<std::string, std::string>>& changes)
{
    std::vector<std::wstring> vars;
    if (wchar_t* all = ::GetEnvironmentStringsW())
    {
        for (const wchar_t* p = all; *p; p += wcslen(p) + 1)
            vars.emplace_back(p);
        ::FreeEnvironmentStringsW(all);
    }
    auto name_of = [](const std::wstring& v) {
        const size_t eq = v.find(L'=', 1);   // "=C:=C:\x" names start with '='
        return eq == std::wstring::npos ? v : v.substr(0, eq);
    };
    for (const auto& ch : changes)
    {
        const std::wstring name = wide(ch.first);
        for (size_t i = 0; i < vars.size();)
            if (::CompareStringOrdinal(name_of(vars[i]).c_str(), -1, name.c_str(), -1, TRUE) == CSTR_EQUAL)
                vars.erase(vars.begin() + (long)i);
            else
                ++i;
        if (!ch.second.empty())
            vars.push_back(name + L"=" + wide(ch.second));
    }
    std::sort(vars.begin(), vars.end(), [&](const std::wstring& a, const std::wstring& b) {
        return ::CompareStringOrdinal(name_of(a).c_str(), -1, name_of(b).c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    std::wstring block;
    for (const std::wstring& v : vars)
    {
        block += v;
        block += L'\0';
    }
    block += L'\0';
    return block;
}

void reader(std::shared_ptr<Process::State> st, HANDLE h, bool err)
{
    std::string buf(65536, '\0');
    bool        last_read = false;
    for (;;)
    {
        // Told to stop (the program has gone, kDrainMs after): what is in the
        // pipe now is read once more, then no more -- a child of the program
        // writing on and on would otherwise keep this reading for ever, and
        // the exit would never be reported (review 2026-11-20b).
        if (st->stop_readers)
        {
            DWORD avail = 0;
            if (last_read || !::PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr) || avail == 0)
                break;
            last_read = true;
        }
        DWORD got = 0;
        if (!::ReadFile(h, &buf[0], (DWORD)buf.size(), &got, nullptr) || got == 0)
            break;   // ERROR_BROKEN_PIPE: the program closed its end (or the waiter cancelled)
        deliver(st, err, buf.substr(0, got));
    }
    ::CloseHandle(h);
    reader_done(*st);
}

void writer(std::shared_ptr<Process::State> st)
{
    for (;;)
    {
        std::string chunk;
        {
            std::unique_lock<std::mutex> lk(st->wm);
            st->wcv.wait(lk, [&] { return !st->wq.empty() || st->w_close; });
            if (st->wq.empty())
                break;   // closing, and nothing left
            chunk = std::move(st->wq.front());
            st->wq.pop_front();
        }
        size_t at = 0;
        while (at < chunk.size())
        {
            DWORD put = 0;
            if (!::WriteFile(st->in_w, chunk.data() + at, (DWORD)(chunk.size() - at), &put, nullptr))
            {
                std::lock_guard<std::mutex> lk(st->wm);
                st->wq.clear();
                st->w_close = true;
                break;
            }
            at += put;
        }
    }
    {
        std::lock_guard<std::mutex> lk(st->wm);
        st->w_open = false;
    }
    ::CloseHandle(st->in_w);
    st->in_w = nullptr;
}

void waiter(std::shared_ptr<Process::State> st, std::thread out_t, std::thread err_t)
{
    ::WaitForSingleObject(st->proc, INFINITE);
    // A reader blocked on a pipe something else still holds is woken by
    // cancelling its ReadFile (ERROR_OPERATION_ABORTED); one with data still
    // in the pipe reads it first, since a read with data waiting never blocks.
    struct Readers
    {
        std::thread* t[2];
    } rs{ { &out_t, &err_t } };
    drain_readers(*st, [](void* ctx) {
        for (std::thread* t : ((Readers*)ctx)->t)
            if (t->joinable())
                ::CancelSynchronousIo((HANDLE)t->native_handle());
    }, &rs);
    if (out_t.joinable())
        out_t.join();
    if (err_t.joinable())
        err_t.join();
    DWORD code = (DWORD)-1;
    ::GetExitCodeProcess(st->proc, &code);
    deliver_exit(st, (int)code);
}

// A batch file is run by cmd.exe, which reads the command line by rules of its
// own: a `"` in an argument ends the quoting join_command_line() put round it
// (its `\"` means nothing there), so `x" & calc & "` runs calc; `%NAME%` is
// expanded even inside quotes; a line break starts another command. No quoting
// makes those safe, so an argument holding one is refused -- the choice Rust
// made for the same hole (CVE-2024-24576, review 2026-11-04g).
bool is_batch_file(const std::string& program)
{
    std::string p = program;
    while (!p.empty() && (p.back() == ' ' || p.back() == '.'))
        p.pop_back();   // Windows drops trailing dots and spaces from a name
    if (p.size() < 4)
        return false;
    std::string ext = p.substr(p.size() - 4);
    for (char& c : ext)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return ext == ".bat" || ext == ".cmd";
}

bool spawn(const Options& o, const std::shared_ptr<Process::State>& st)
{
    if (is_batch_file(o.program))
        for (const std::string& a : o.args)
            if (a.find_first_of("\"%\r\n") != std::string::npos)
            {
                st->error = "could not start " + o.program + ": a batch file's argument cannot hold a \", a % "
                            "or a line break -- cmd.exe would read it as part of the command";
                return false;
            }
    // A bare name is resolved here, so CreateProcessW is handed a full path and
    // does no search of its own (which would try the current directory).
    std::string program = o.program;
    if (program.find_first_of("\\/:") == std::string::npos)
    {
        program = search_program(o.program);
        if (program.empty())
        {
            st->error = "could not start " + o.program + ": not found on PATH";
            return false;
        }
    }
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE in_r = nullptr, in_w = nullptr, out_r = nullptr, out_w = nullptr, err_r = nullptr, err_w = nullptr;
    auto close_all = [&] {
        for (HANDLE h : { in_r, in_w, out_r, out_w, err_r, err_w })
            if (h)
                ::CloseHandle(h);
    };
    if (!::CreatePipe(&in_r, &in_w, &sa, 0) || !::CreatePipe(&out_r, &out_w, &sa, 0) ||
        (!o.merge_stderr && !::CreatePipe(&err_r, &err_w, &sa, 0)))
    {
        st->error = "could not make pipes: " + last_error_text(::GetLastError());
        close_all();
        return false;
    }
    // Our ends stay ours.
    ::SetHandleInformation(in_w, HANDLE_FLAG_INHERIT, 0);
    ::SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    if (err_r)
        ::SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

    HANDLE child[3] = { in_r, out_w, o.merge_stderr ? out_w : err_w };
    const DWORD n_child = o.merge_stderr ? 2 : 3;

    SIZE_T attr_size = 0;
    ::InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
    std::string attr_mem(attr_size, '\0');
    auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(&attr_mem[0]);
    ::InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size);
    ::UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, child, n_child * sizeof(HANDLE),
                                nullptr, nullptr);

    STARTUPINFOEXW si{};
    si.StartupInfo.cb         = sizeof(si);
    si.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput  = child[0];
    si.StartupInfo.hStdOutput = child[1];
    si.StartupInfo.hStdError  = child[2];
    si.lpAttributeList        = attrs;

    std::vector<std::string> argv{ program };
    argv.insert(argv.end(), o.args.begin(), o.args.end());
    // A batch file's arguments are all quoted: bare, `x&calc` is two commands to cmd.exe.
    std::wstring cmd = wide(join_quoted(argv, is_batch_file(o.program) ? 1 : argv.size()));
    std::wstring env = o.env.empty() ? std::wstring() : env_block(o.env);
    std::wstring cwd = wide(o.cwd);

    DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW | CREATE_SUSPENDED;
    PROCESS_INFORMATION pi{};
    const BOOL ok = ::CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, flags,
                                     env.empty() ? nullptr : (LPVOID)env.data(),
                                     cwd.empty() ? nullptr : cwd.c_str(), &si.StartupInfo, &pi);
    const DWORD why = ::GetLastError();
    ::DeleteProcThreadAttributeList(attrs);
    // The child's ends are the child's now.
    ::CloseHandle(in_r);
    in_r = nullptr;
    ::CloseHandle(out_w);
    out_w = nullptr;
    if (err_w)
    {
        ::CloseHandle(err_w);
        err_w = nullptr;
    }
    if (!ok)
    {
        st->error = "could not start " + o.program + ": " + last_error_text(why);
        close_all();
        return false;
    }
    if (o.kill_with_parent)
    {
        st->job = ::CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim{};
        lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (st->job)
        {
            ::SetInformationJobObject(st->job, JobObjectExtendedLimitInformation, &lim, sizeof(lim));
            ::AssignProcessToJobObject(st->job, pi.hProcess);
        }
    }
    ::ResumeThread(pi.hThread);
    ::CloseHandle(pi.hThread);

    st->proc    = pi.hProcess;
    st->pid     = (int)pi.dwProcessId;
    st->in_w    = in_w;
    st->out_r   = out_r;
    st->err_r   = err_r;
    st->running = true;
    st->readers = err_r ? 2 : 1;

    std::thread out_t(reader, st, out_r, false);
    std::thread err_t;
    if (err_r)
        err_t = std::thread(reader, st, err_r, true);
    std::thread(writer, st).detach();
    std::thread(waiter, st, std::move(out_t), std::move(err_t)).detach();
    return true;
}

void kill_now(Process::State& st)
{
    // The handle is ours until State goes: no pid to be reused.
    if (st.proc)
        ::TerminateProcess(st.proc, 1);
}

bool terminate_now(Process::State&) { return false; }

std::string find_program_impl(const std::string& name)
{
    if (name.empty())
        return std::string();
    const std::wstring w = wide(name);
    if (name.find_first_of("\\/:") != std::string::npos)
        return ::GetFileAttributesW(w.c_str()) != INVALID_FILE_ATTRIBUTES ? name : std::string();
    return search_program(name);   // what start() runs: not SearchPathW, which tries the current directory
}

#else // POSIX

// One spawn at a time from pipe() to the parent's close of the child's ends.
std::mutex g_spawn_lock;

// A pipe whose two ends close at an exec.
bool cloexec_pipe(int p[2])
{
#if defined(__linux__)
    return ::pipe2(p, O_CLOEXEC) == 0;
#else
    if (::pipe(p) != 0)
        return false;
    ::fcntl(p[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(p[1], F_SETFD, FD_CLOEXEC);
    return true;
#endif
}

std::string find_on_path(const std::string& prog)
{
    if (prog.find('/') != std::string::npos)
        return prog;
    const char* path = std::getenv("PATH");
    std::string p    = path ? path : "/usr/bin:/bin";
    size_t      at   = 0;
    while (at <= p.size())
    {
        size_t      colon = p.find(':', at);
        std::string dir   = p.substr(at, colon == std::string::npos ? std::string::npos : colon - at);
        std::string full  = (dir.empty() ? std::string(".") : dir) + "/" + prog;
        if (::access(full.c_str(), X_OK) == 0)
            return full;
        if (colon == std::string::npos)
            break;
        at = colon + 1;
    }
    return std::string();
}

void reader(std::shared_ptr<Process::State> st, int fd, bool err)
{
    std::string buf(65536, '\0');
    bool        last_read = false;
    for (;;)
    {
        // In slices, so the waiter can stop a reader whose pipe a program the
        // child started still holds: once told to, it reads what is there
        // once more and leaves -- not "when the pipe is empty", which a child
        // writing on and on never lets happen (review 2026-11-20b).
        if (st->stop_readers)
        {
            if (last_read)
                break;
            last_read = true;
        }
        pollfd pfd = { fd, POLLIN, 0 };
        const int r = ::poll(&pfd, 1, st->stop_readers ? 0 : 100);
        if (r < 0 && errno == EINTR)
            continue;
        if (r == 0)
        {
            if (st->stop_readers)
                break;
            continue;
        }
        if (r < 0)
            break;
        const ssize_t got = ::read(fd, &buf[0], buf.size());
        if (got < 0 && (errno == EINTR || errno == EAGAIN))
            continue;
        if (got <= 0)
            break;
        deliver(st, err, buf.substr(0, (size_t)got));
    }
    ::close(fd);
    reader_done(*st);
}

void writer(std::shared_ptr<Process::State> st)
{
    for (;;)
    {
        std::string chunk;
        {
            std::unique_lock<std::mutex> lk(st->wm);
            st->wcv.wait(lk, [&] { return !st->wq.empty() || st->w_close; });
            if (st->wq.empty())
                break;
            chunk = std::move(st->wq.front());
            st->wq.pop_front();
        }
        size_t at = 0;
        while (at < chunk.size())
        {
            const ssize_t put = ::write(st->in_w, chunk.data() + at, chunk.size() - at);
            if (put < 0 && errno == EINTR)
                continue;
            if (put <= 0)
            {
                std::lock_guard<std::mutex> lk(st->wm);
                st->wq.clear();
                st->w_close = true;
                break;
            }
            at += (size_t)put;
        }
    }
    {
        std::lock_guard<std::mutex> lk(st->wm);
        st->w_open = false;
    }
    ::close(st->in_w);
    st->in_w = -1;
}

void waiter(std::shared_ptr<Process::State> st, std::thread out_t, std::thread err_t)
{
    // Exited, but left a zombie (WNOWAIT): its pid stays its own, so a kill()
    // meanwhile is harmless, until the reap below under kill_m.
    siginfo_t info;
    while (::waitid(P_PID, (id_t)st->pid, &info, WEXITED | WNOWAIT) < 0 && errno == EINTR)
    {
    }
    drain_readers(*st, [](void*) {}, nullptr);   // the readers' poll slices see stop_readers
    if (out_t.joinable())
        out_t.join();
    if (err_t.joinable())
        err_t.join();
    int status = 0;
    {
        std::lock_guard<std::mutex> lk(st->kill_m);
        while (::waitpid(st->pid, &status, 0) < 0 && errno == EINTR)
        {
        }
        st->reaped = true;
    }
    int code = -1;
    if (WIFEXITED(status))
        code = WEXITSTATUS(status);
    else if (WIFSIGNALED(status))
        code = 128 + WTERMSIG(status);
    deliver_exit(st, code);
}

bool spawn(const Options& o, const std::shared_ptr<Process::State>& st)
{
    // A program that dies with input still queued must not take this one
    // with it: the writer's write() then fails with EPIPE instead.
    ::signal(SIGPIPE, SIG_IGN);
    const std::string path = find_on_path(o.program);
    if (path.empty())
    {
        st->error = "could not start " + o.program + ": not found on PATH";
        return false;
    }
    // Held until the child's ends are closed in this process: a second
    // spawn() on another thread then cannot fork while they are open here.
    std::lock_guard<std::mutex> spawning(g_spawn_lock);
    int in_p[2] = { -1, -1 }, out_p[2] = { -1, -1 }, err_p[2] = { -1, -1 }, fail_p[2] = { -1, -1 };
    if (!cloexec_pipe(in_p) || !cloexec_pipe(out_p) || (!o.merge_stderr && !cloexec_pipe(err_p)) ||
        !cloexec_pipe(fail_p))
    {
        st->error = std::string("could not make pipes: ") + std::strerror(errno);
        for (int fd : { in_p[0], in_p[1], out_p[0], out_p[1], err_p[0], err_p[1], fail_p[0], fail_p[1] })
            if (fd >= 0)
                ::close(fd);
        return false;
    }

    // Everything the child needs is built before fork: after it, only
    // async-signal-safe calls.
    std::vector<std::string> args{ o.program };
    args.insert(args.end(), o.args.begin(), o.args.end());
    std::vector<char*> argv;
    for (std::string& a : args)
        argv.push_back(&a[0]);
    argv.push_back(nullptr);

    std::vector<std::string> envs;
    for (char** e = environ; e && *e; ++e)
    {
        std::string v(*e);
        const std::string name = v.substr(0, v.find('='));
        bool changed = false;
        for (const auto& ch : o.env)
            changed = changed || ch.first == name;
        if (!changed)
            envs.push_back(v);
    }
    for (const auto& ch : o.env)
        if (!ch.second.empty())
            envs.push_back(ch.first + "=" + ch.second);
    std::vector<char*> envp;
    for (std::string& e : envs)
        envp.push_back(&e[0]);
    envp.push_back(nullptr);

    const pid_t pid = ::fork();
    if (pid < 0)
    {
        st->error = std::string("could not start ") + o.program + ": " + std::strerror(errno);
        // The pipes were open, and nothing else closes them (review 2026-11-04d).
        for (int fd : { in_p[0], in_p[1], out_p[0], out_p[1], err_p[0], err_p[1], fail_p[0], fail_p[1] })
            if (fd >= 0)
                ::close(fd);
        return false;
    }
    if (pid == 0)
    {
#if defined(__linux__)
        if (o.kill_with_parent)
            ::prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
        // dup2() gives 0, 1 and 2 without close-on-exec; an end that already
        // is that number (this process ran with it closed) has the flag
        // cleared instead. Everything else closes at the exec.
        auto put = [](int from, int to) {
            if (from == to)
                ::fcntl(to, F_SETFD, 0);
            else
                ::dup2(from, to);
        };
        put(in_p[0], 0);
        put(out_p[1], 1);
        put(o.merge_stderr ? out_p[1] : err_p[1], 2);
        if (!o.cwd.empty() && ::chdir(o.cwd.c_str()) != 0)
        {
            const int e = errno;
            (void)!::write(fail_p[1], &e, sizeof e);
            ::_exit(127);
        }
        ::execve(path.c_str(), argv.data(), envp.data());
        const int e = errno;
        (void)!::write(fail_p[1], &e, sizeof e);
        ::_exit(127);
    }
    ::close(in_p[0]);
    ::close(out_p[1]);
    if (err_p[1] >= 0)
        ::close(err_p[1]);
    ::close(fail_p[1]);
    int     child_errno = 0;
    ssize_t got;
    while ((got = ::read(fail_p[0], &child_errno, sizeof child_errno)) < 0 && errno == EINTR)
    {
    }
    ::close(fail_p[0]);
    if (got == (ssize_t)sizeof child_errno)
    {
        st->error = "could not start " + o.program + ": " + std::strerror(child_errno);
        ::waitpid(pid, nullptr, 0);
        ::close(in_p[1]);
        ::close(out_p[0]);
        if (err_p[0] >= 0)
            ::close(err_p[0]);
        return false;
    }

    st->pid     = (int)pid;
    st->in_w    = in_p[1];
    st->out_r   = out_p[0];
    st->err_r   = err_p[0];
    st->running = true;
    st->readers = err_p[0] >= 0 ? 2 : 1;

    std::thread out_t(reader, st, out_p[0], false);
    std::thread err_t;
    if (err_p[0] >= 0)
        err_t = std::thread(reader, st, err_p[0], true);
    std::thread(writer, st).detach();
    std::thread(waiter, st, std::move(out_t), std::move(err_t)).detach();
    return true;
}

void kill_now(Process::State& st)
{
    std::lock_guard<std::mutex> lk(st.kill_m);
    if (st.pid > 0 && !st.reaped)
        ::kill(st.pid, SIGKILL);
}

bool terminate_now(Process::State& st)
{
    std::lock_guard<std::mutex> lk(st.kill_m);
    return st.pid > 0 && !st.reaped && ::kill(st.pid, SIGTERM) == 0;
}

std::string find_program_impl(const std::string& name)
{
    if (name.empty())
        return std::string();
    if (name.find('/') != std::string::npos)
        return ::access(name.c_str(), X_OK) == 0 ? name : std::string();
    return find_on_path(name);
}

#endif

} // namespace

//-----------------------------------------------------------------------------
// The handle
//-----------------------------------------------------------------------------

Process Process::start(const Options& options)
{
    Process p;
    p.owner_     = std::make_shared<Owner>();
    p.owner_->st = std::make_shared<State>();
    p.state_     = p.owner_->st.get();
    if (options.program.empty())
        p.state_->error = "no program to start";
    else
        spawn(options, p.owner_->st);
    return p;
}

const std::string& Process::error() const
{
    return state_ ? state_->error : kNoError;
}

int Process::pid() const
{
    return state_ ? state_->pid : 0;
}

bool Process::running() const
{
    return state_ && state_->running;
}

int Process::exit_code() const
{
    return state_ ? state_->exit_code : -1;
}

bool Process::write(const std::string& bytes)
{
    if (!valid())
        return false;
    {
        std::lock_guard<std::mutex> lk(state_->wm);
        if (state_->w_close || !state_->w_open)
            return false;
        state_->wq.push_back(bytes);
    }
    state_->wcv.notify_one();
    return true;
}

void Process::close_stdin()
{
    if (!state_)
        return;
    {
        std::lock_guard<std::mutex> lk(state_->wm);
        state_->w_close = true;
    }
    state_->wcv.notify_one();
}

void Process::kill()
{
    if (state_ && state_->running)
        kill_now(*state_);
}

bool Process::terminate()
{
    return state_ && state_->running && terminate_now(*state_);
}

void Process::detach()
{
    if (!state_)
        return;
    state_->detached = true;
    state_->alive    = false;
    state_->on_out   = nullptr;
    state_->on_err   = nullptr;
    state_->on_exit  = nullptr;
    std::lock_guard<std::mutex> lk(state_->direct_m);
    state_->direct_out  = nullptr;
    state_->direct_exit = nullptr;
}

bool Process::wait_for_exit(int timeout_ms)
{
    if (!state_ || state_->pid <= 0)
        return true;
    std::unique_lock<std::mutex> lk(state_->exit_m);
    return state_->exit_cv.wait_for(lk, std::chrono::milliseconds(timeout_ms < 0 ? 0 : timeout_ms),
                                    [&] { return state_->exited; });
}

std::string find_program(const std::string& name) { return find_program_impl(name); }

RunResult run(const Options& options, int timeout_ms, bool kill_on_timeout)
{
    RunResult r;
    if (options.program.empty())
    {
        r.error = "no program to start";
        return r;
    }
    // What the reader and waiter threads write into. Shared: a program walked
    // away from goes on after this returns (its output is dropped then).
    struct Ctx
    {
        std::mutex              m;
        std::condition_variable cv;
        std::string             out;
        bool                    exited = false;
        int                     code   = -1;
    };
    auto ctx = std::make_shared<Ctx>();

    Process p;
    p.owner_     = std::make_shared<Process::Owner>();
    p.owner_->st = std::make_shared<Process::State>();
    p.state_     = p.owner_->st.get();
    Process::State& st = *p.state_;
    {
        std::lock_guard<std::mutex> lk(st.direct_m);
        st.direct_out = [ctx](bool, const std::string& chunk) {
            std::lock_guard<std::mutex> l(ctx->m);
            // 16 MB is far past any answer a question to a tool has.
            if (ctx->out.size() < ((size_t)16 << 20))
                ctx->out += chunk;
        };
        st.direct_exit = [ctx](int code) {
            {
                std::lock_guard<std::mutex> l(ctx->m);
                ctx->exited = true;
                ctx->code   = code;
            }
            ctx->cv.notify_all();
        };
    }
    if (!spawn(options, p.owner_->st))
    {
        r.error = st.error;
        return r;
    }
    r.started = true;
    p.close_stdin();

    std::unique_lock<std::mutex> lk(ctx->m);
    const bool done = ctx->cv.wait_for(lk, std::chrono::milliseconds(timeout_ms < 0 ? 0 : timeout_ms),
                                       [&] { return ctx->exited; });
    if (!done)
    {
        r.timed_out = true;
        if (kill_on_timeout)
        {
            lk.unlock();
            kill_now(st);
            lk.lock();
            ctx->cv.wait_for(lk, std::chrono::seconds(2), [&] { return ctx->exited; });
        }
    }
    r.output    = ctx->out;
    r.exit_code = ctx->exited ? ctx->code : -1;
    // Read under the lock: the waiter thread writes it, and may be doing so now.
    const bool exited = ctx->exited;
    lk.unlock();
    if (!exited)
        p.detach();   // still running: walked away from, or a kill not yet heard
    return r;
}

void Process::on_stdout(std::function<void(const std::string&)> fn)
{
    if (state_)
        state_->on_out = std::move(fn);
}

void Process::on_stderr(std::function<void(const std::string&)> fn)
{
    if (state_)
        state_->on_err = std::move(fn);
}

void Process::on_exit(std::function<void(int)> fn)
{
    if (state_)
        state_->on_exit = std::move(fn);
}

} // namespace process
} // namespace dil
