// dil::work -- downloads: the system's downloader's
// front, and download(), which is dil::net inside the built-in task
// "dil.download", resuming with Range where a stopped run left off.
//
// Its own translation unit: an app that names no download links none of it,
// and the "dil.download" task is registered only where download() can be
// called -- which is every process of an app that calls it, a job's own
// included, since it is the same libmain.so.
//
// State, in dil::work's directory (<files>/dil_work):
//   dl-<id>.txt       a download() one's: state, received, total, path, error
//   outstanding.txt   ids the app started and the hook has not yet heard end
//
// Beside a stopped download's <path>.part, <path>.part.meta holds the answer's
// ETag (or Last-Modified): what the resumed run's If-Range carries, so a file
// that changed on the server comes whole (200) rather than as a 206 of the new
// file appended to the old one's half.

#include "dil/work/dil_work.h"
#include "dil/runtime/dil_local_path.h"
#include "dil/work/dil_work_backend.h"

#include "dil/net/dil_net.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_log.h"

#if DIL_FEATURE_NOTIFICATIONS
#include "dil/notify/dil_notify.h"
#endif

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#define LOGE(...) ::dil::log_error("dil.work", __VA_ARGS__)
#define LOGI(...) ::dil::log_info("dil.work", __VA_ARGS__)

namespace dil {
namespace work {
namespace {

//-----------------------------------------------------------------------------
// Files, with UTF-8 paths on every platform
//-----------------------------------------------------------------------------

#ifdef _WIN32
std::wstring wide(const std::string& s)
{
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n > 0 ? n : 0, L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
FILE* open_file(const std::string& p, const char* mode)
{
    return ::_wfopen(wide(p).c_str(), wide(mode).c_str());
}
bool move_file(const std::string& from, const std::string& to)
{
    return ::MoveFileExW(wide(from).c_str(), wide(to).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
}
void remove_file(const std::string& p) { ::DeleteFileW(wide(p).c_str()); }
int64_t file_size(const std::string& p)
{
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!::GetFileAttributesExW(wide(p).c_str(), GetFileExInfoStandard, &a))
        return -1;
    return ((int64_t)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}
const char kSep = '\\';
#else
FILE* open_file(const std::string& p, const char* mode) { return ::fopen(p.c_str(), mode); }
bool  move_file(const std::string& from, const std::string& to) { return ::rename(from.c_str(), to.c_str()) == 0; }
void  remove_file(const std::string& p) { ::unlink(p.c_str()); }
int64_t file_size(const std::string& p)
{
    struct stat st;
    return ::stat(p.c_str(), &st) == 0 ? (int64_t)st.st_size : -1;
}
const char kSep = '/';
#endif

bool is_absolute(const std::string& p)
{
#ifdef _WIN32
    return (p.size() > 2 && p[1] == ':') || (p.size() > 1 && (p[0] == '\\' || p[0] == '/'));
#else
    return !p.empty() && p[0] == '/';
#endif
}

std::string absolute(const std::string& p)
{
    if (is_absolute(p))
        return p;
    return dil::platform::files_dir() + kSep + p;
}

std::string read_all(const std::string& path)
{
    std::string out;
    if (FILE* f = open_file(path, "rb"))
    {
        char   buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            out.append(buf, n);
        fclose(f);
    }
    return out;
}

// Written beside and moved over, so a reader in another process never sees half.
void write_all(const std::string& path, const std::string& text)
{
    const std::string tmp = path + ".tmp";
    if (FILE* f = open_file(tmp, "wb"))
    {
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
        move_file(tmp, path);
    }
}

bool append_file(const std::string& from, const std::string& to)
{
    FILE* in = open_file(from, "rb");
    if (!in)
        return false;
    FILE* out = open_file(to, "ab");
    if (!out)
    {
        fclose(in);
        return false;
    }
    char   buf[64 * 1024];
    size_t n;
    bool   ok = true;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n)
        {
            ok = false;
            break;
        }
    fclose(in);
    fclose(out);
    return ok;
}

std::vector<std::string> lines(const std::string& text)
{
    std::vector<std::string> out;
    size_t at = 0;
    while (at < text.size())
    {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos)
            nl = text.size();
        out.push_back(text.substr(at, nl - at));
        at = nl + 1;
    }
    return out;
}

//-----------------------------------------------------------------------------
// A download()'s request, as the task's data: key=value lines
//-----------------------------------------------------------------------------

std::string escape(const std::string& s)
{
    std::string out;
    for (char c : s)
    {
        if (c == '%') out += "%25";
        else if (c == '\n') out += "%0A";
        else if (c == '\r') out += "%0D";
        else out += c;
    }
    return out;
}

std::string unescape(const std::string& s)
{
    return dil::percent_decoded(s);   // checked escapes (review 2026-11-08)
}

struct Job
{
    int64_t     id = 0;
    std::string url, path, title, on_done;
    bool        unmetered = false;
    std::vector<std::pair<std::string, std::string>> headers;
    std::vector<std::string> pins;
};

std::string encode(const Job& j)
{
    std::string s = "id=" + std::to_string(j.id) + "\nurl=" + escape(j.url) + "\npath=" + escape(j.path) +
                    "\ntitle=" + escape(j.title) + "\ndone=" + escape(j.on_done) + "\n";
    for (const auto& h : j.headers)
        s += "h=" + escape(h.first) + ":" + escape(h.second) + "\n";
    for (const auto& p : j.pins)
        s += "pin=" + escape(p) + "\n";
    return s;
}

Job decode(const std::string& data)
{
    Job j;
    for (const std::string& l : lines(data))
    {
        const size_t eq = l.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = l.substr(0, eq), v = unescape(l.substr(eq + 1));
        if (k == "id") j.id = strtoll(v.c_str(), nullptr, 10);
        else if (k == "url") j.url = v;
        else if (k == "path") j.path = v;
        else if (k == "title") j.title = v;
        else if (k == "done") j.on_done = v;
        else if (k == "pin") j.pins.push_back(v);
        else if (k == "h")
        {
            const size_t c = v.find(':');
            if (c != std::string::npos)
                j.headers.push_back({ v.substr(0, c), v.substr(c + 1) });
        }
    }
    return j;
}

//-----------------------------------------------------------------------------
// A download()'s state file
//-----------------------------------------------------------------------------

std::string state_file(int64_t id) { return detail::state_dir() + kSep + "dl-" + std::to_string(id) + ".txt"; }

void write_state(int64_t id, DownloadState st, int64_t received, int64_t total, const std::string& path,
                 const std::string& error)
{
    write_all(state_file(id), std::to_string((int)st) + "\n" + std::to_string(received) + "\n" +
                                  std::to_string(total) + "\n" + escape(path) + "\n" + escape(error) + "\n");
}

DownloadStatus read_state(int64_t id)
{
    DownloadStatus s;
    s.id                            = id;
    const std::vector<std::string> l = lines(read_all(state_file(id)));
    if (l.size() < 4)
        return s;
    s.state    = (DownloadState)atoi(l[0].c_str());
    s.received = strtoll(l[1].c_str(), nullptr, 10);
    s.total    = strtoll(l[2].c_str(), nullptr, 10);
    s.path     = unescape(l[3]);
    if (l.size() > 4)
        s.error = unescape(l[4]);
    return s;
}

//-----------------------------------------------------------------------------
// The task
//-----------------------------------------------------------------------------

#if DIL_FEATURE_NOTIFICATIONS
int notify_id(int64_t id) { return 0x60000000 | (int)(id & 0x0fffffff); }
#endif

void announce(const Job& j, DownloadState st, int64_t received, int64_t total)
{
#if DIL_FEATURE_NOTIFICATIONS
    if (j.title.empty())
        return;
    dil::notify::Notification n;
    n.id      = notify_id(j.id);
    n.channel = "downloads";
    n.title   = j.title;
    n.silent  = true;
    if (st == DownloadState::Running)
    {
        n.ongoing = true;
        if (total > 0)
        {
            n.progress     = (int)(received * 1000 / total);
            n.progress_max = 1000;
            n.body         = std::to_string(received * 100 / total) + "%";
        }
        else
            n.progress = -2;
    }
    else if (st == DownloadState::Done)
        n.body = "Done";
    else if (st == DownloadState::Failed)
        n.body = "Failed";
    else
    {
        dil::notify::cancel(n.id);   // paused: it will be back
        return;
    }
    dil::notify::show(n);
#else
    (void)j; (void)st; (void)received; (void)total;
#endif
}

void run_done_task(const Job& j, bool ok, const std::string& path)
{
    if (j.on_done.empty())
        return;
    Request q;
    q.task      = j.on_done;
    q.tag       = "dil.download.done:" + std::to_string(j.id);
    q.data      = std::to_string(j.id) + "\n" + (ok ? "done" : "failed") + "\n" + path;
    q.persisted = false;
    schedule(q);
}

std::string meta_file_for(const std::string& part) { return part + ".meta"; }

struct Running
{
    Job     job;
    FILE*   file  = nullptr;
    int64_t had   = 0;    // bytes of .part before this run
    int64_t got   = 0;    // bytes this run
    int64_t total = -1;
    bool    write_failed = false;   // an fwrite came up short (disk full?)
    std::string part, fresh;
    std::chrono::steady_clock::time_point last{};
    dil::net::Handle handle;
};

// Whether a 206 is of the bytes that were asked for: its Content-Range starts
// where the .part ends. No Content-Range at all is taken on trust.
bool range_from(const dil::net::Response& r, int64_t at)
{
    const std::string v = r.headers.value("Content-Range");   // "bytes 100-199/200"
    if (v.empty())
        return true;
    const size_t p = v.find_first_of("0123456789");
    return p != std::string::npos && strtoll(v.c_str() + p, nullptr, 10) == at;
}

// This run's bytes onto the end of the .part. An append that came up short
// leaves a .part that is not the file's beginning: it goes, and the next run
// starts clean, rather than resume from a seam.
bool extend_part(const Running& run)
{
    if (append_file(run.fresh, run.part))
        return true;
    remove_file(run.part);
    remove_file(meta_file_for(run.part));
    return false;
}

// What identifies the body the .part now begins, for the resume's If-Range. A
// weak ETag is no good to If-Range (RFC 9110 13.1.5); Last-Modified then. With
// neither, no meta: a Range alone, rather than a validator of another body.
void remember_validator(const dil::net::Response& r, const std::string& part)
{
    std::string v = r.headers.value("ETag");
    if (v.compare(0, 2, "W/") == 0)
        v.clear();
    if (v.empty())
        v = r.headers.value("Last-Modified");
    if (!v.empty())
        write_all(meta_file_for(part), v);
    else
        remove_file(meta_file_for(part));
}

Result download_task(Task& t)
{
    auto run = std::make_shared<Running>();
    run->job        = decode(t.data());
    const Job& j    = run->job;
    if (j.url.empty() || j.path.empty() || j.id == 0)
        return Result::Failure;
    run->part = j.path + ".part";
    run->had  = file_size(run->part);
    if (run->had < 0)
        run->had = 0;
    // A resumed run writes beside the .part until the answer says whether the
    // server honoured the Range (206) or sent the whole thing again (200).
    run->fresh = run->had > 0 ? run->part + ".new" : run->part;
    run->file  = open_file(run->fresh, "wb");
    if (!run->file)
    {
        write_state(j.id, DownloadState::Failed, 0, -1, j.path, "cannot write " + run->fresh);
        return Result::Failure;
    }
    write_state(j.id, DownloadState::Running, run->had, -1, j.path, "");
    announce(j, DownloadState::Running, run->had, -1);

    dil::net::Request q(dil::net::Method::Get, j.url);
    for (const auto& h : j.headers)
        q.header(h.first, h.second);
    for (const auto& p : j.pins)
        q.pin(p);
    q.use_cookies = false;
    if (run->had > 0)
    {
        q.header("Range", "bytes=" + std::to_string(run->had) + "-");
        // What the .part is of, when the run that made it said: the server
        // then answers the whole new body (200) if the file changed, never a
        // 206 of the new one to append to the old one's half. With nothing
        // remembered the Range goes alone, as it always did.
        const std::string v = read_all(meta_file_for(run->part));
        if (!v.empty())
            q.header("If-Range", v);
    }
    q.on_chunk = [run](const uint8_t* data, size_t n) {
        if (run->file && fwrite(data, 1, n, run->file) != n)
        {
            // Disk full, or the file yanked: nothing more lands, and the run
            // breaks off now rather than finishing as a silently short "Done".
            fclose(run->file);
            run->file         = nullptr;
            run->write_failed = true;
            run->handle.cancel();
        }
        run->got += (int64_t)n;
    };
    q.on_progress = [run](const dil::net::Progress& p) {
        // A resume the server answered with the whole file (200: it changed,
        // or it ignores Range) starts again from 0, and is written beside
        // the .part rather than after it: what is had does not count.
        const int64_t base = run->had > 0 && p.status == 200 ? 0 : run->had;
        if (p.to_receive > 0)
            run->total = base + p.to_receive;
        const auto now = std::chrono::steady_clock::now();
        if (now - run->last < std::chrono::seconds(1))
            return;
        run->last = now;
        write_state(run->job.id, DownloadState::Running, base + run->got, run->total, run->job.path, "");
        announce(run->job, DownloadState::Running, base + run->got, run->total);
    };

    Task* const task = &t;
    run->handle = dil::net::send(q, [run, task](const dil::net::Response& r) {
        if (run->file)
        {
            fclose(run->file);
            run->file = nullptr;
        }
        const Job& j = run->job;

        // cancel_download() already wrote its Failed state while this run was
        // being stopped; the Paused below must not write over it. The part
        // files go again here: its remove may have lost to the open handle.
        const DownloadStatus seen = read_state(j.id);
        if (seen.state == DownloadState::Failed && seen.error == "cancelled")
        {
            remove_file(run->part);
            remove_file(run->fresh);
            remove_file(meta_file_for(run->part));
            task->finish(Result::Failure);
            return;
        }

        // A short fwrite broke the run off: what was written cannot be
        // trusted to be whole, so it goes, and the next run starts clean.
        if (run->write_failed)
        {
            remove_file(run->fresh);
            remove_file(run->part);
            remove_file(meta_file_for(run->part));
            write_state(j.id, DownloadState::Paused, 0, -1, j.path,
                        "the download could not be written (disk full?)");
            announce(j, DownloadState::Paused, 0, -1);
            task->finish(Result::Retry);
            return;
        }

        bool whole   = false;
        bool restart = false;   // the .part is not this file's beginning: gone, and the next run starts clean
        if (r.ok())
        {
            if (run->had > 0 && r.status == 206)
            {
                if (range_from(r, run->had))
                    whole = extend_part(*run);
                else
                {
                    // Not the bytes asked for: what is kept cannot be trusted.
                    remove_file(run->part);
                    remove_file(meta_file_for(run->part));
                }
                remove_file(run->fresh);
            }
            else if (run->had > 0)
                whole = move_file(run->fresh, run->part);   // the whole body again
            else
                whole = true;
        }
        else if (r.status == 416 && run->had > 0)
        {
            // Nothing past what we have: complete -- or the file is shorter
            // now than the .part (it changed, and no validator went with the
            // Range to say so). The 416's Content-Range, "bytes */<length>",
            // tells the two apart; without one it is taken on trust.
            remove_file(run->fresh);
            const std::string cr   = r.headers.value("Content-Range");
            const size_t      star = cr.find("*/");
            if (star == std::string::npos || strtoll(cr.c_str() + star + 2, nullptr, 10) == run->had)
                whole = true;
            else
            {
                remove_file(run->part);
                remove_file(meta_file_for(run->part));
                restart = true;
            }
        }

        if (whole && move_file(run->part, j.path))
        {
            remove_file(meta_file_for(run->part));
            const int64_t size = file_size(j.path);
            write_state(j.id, DownloadState::Done, size, size, j.path, "");
            announce(j, DownloadState::Done, size, size);
            run_done_task(j, true, j.path);
            task->finish(Result::Success);
            return;
        }

        // Not finished. A network failure or a stop keeps the .part for the
        // next run; a refusal (a 4xx that is not a Range problem) is final.
        if (run->had > 0)
        {
            // A 206 that broke off part-way is still the next bytes of the
            // file: kept, so the next run goes on from there. (They were
            // dropped, and every run began at the same offset again: a big
            // file over a flaky link never finished.)
            if (r.status == 206 && !r.ok() && range_from(r, run->had))
                extend_part(*run);
            // A 200 to the resume is the server's file from its first byte --
            // it changed, or ignores Range -- and what came of it is that
            // file's beginning: it becomes the .part, with its validator.
            // Dropped, the next run sent the old .part's If-Range again, got
            // the whole file again, and a changed file over a flaky link never
            // finished.
            else if (r.status == 200 && run->got > 0 && move_file(run->fresh, run->part))
                remember_validator(r, run->part);
            remove_file(run->fresh);
        }
        else if (r.status != 200)
        {
            // Whatever came with another answer -- a 503's error page -- is not
            // the file. Kept as the .part, it was resumed with a Range and the
            // page became the file's first bytes, reported Done.
            remove_file(run->part);
            remove_file(meta_file_for(run->part));
        }
        else
            remember_validator(r, run->part);   // the .part kept for the next run is this answer's
        const bool final = !restart && r.error == dil::net::Error::None && r.status >= 400 && r.status < 500 &&
                           r.status != 408 && r.status != 429;
        if (final)
        {
            remove_file(run->part);
            remove_file(meta_file_for(run->part));
            const std::string why = "HTTP " + std::to_string(r.status);
            write_state(j.id, DownloadState::Failed, 0, -1, j.path, why);
            announce(j, DownloadState::Failed, 0, -1);
            run_done_task(j, false, j.path);
            task->finish(Result::Failure);
            return;
        }
        write_state(j.id, DownloadState::Paused, file_size(run->part) > 0 ? file_size(run->part) : 0, run->total,
                    j.path, r.message);
        announce(j, DownloadState::Paused, 0, -1);
        task->finish(Result::Retry);
    });
    t.on_stop([run] { run->handle.cancel(); });
    return Result::Pending;
}

DIL_TASK("dil.download", &download_task);

//-----------------------------------------------------------------------------
// Outstanding downloads, for the hook
//-----------------------------------------------------------------------------

std::mutex g_outstanding_lock;
void (*g_hook)(const DownloadStatus&) = nullptr;
dil::TimerHandle g_poll;

std::string outstanding_file() { return detail::state_dir() + kSep + "outstanding.txt"; }

std::vector<int64_t> outstanding()
{
    std::vector<int64_t> ids;
    for (const std::string& l : lines(read_all(outstanding_file())))
        if (!l.empty())
            ids.push_back(strtoll(l.c_str(), nullptr, 10));
    return ids;
}

void write_outstanding(const std::vector<int64_t>& ids)
{
    std::string s;
    for (int64_t id : ids)
        s += std::to_string(id) + "\n";
    write_all(outstanding_file(), s);
}

void poll()
{
    if (!g_hook)
        return;
    std::vector<DownloadStatus> ended;
    {
        std::lock_guard<std::mutex> hold(g_outstanding_lock);
        std::vector<int64_t> ids = outstanding(), keep;
        for (int64_t id : ids)
        {
            const DownloadStatus s = download_status(id);
            if (s.state == DownloadState::Done || s.state == DownloadState::Failed ||
                s.state == DownloadState::Unknown)
                ended.push_back(s);
            else
                keep.push_back(id);
        }
        if (keep.size() != ids.size())
            write_outstanding(keep);
    }
    for (const DownloadStatus& s : ended)
        if (s.state != DownloadState::Unknown)
            g_hook(s);
}

} // namespace

namespace detail {
void remember_download(int64_t id)
{
    std::lock_guard<std::mutex> hold(g_outstanding_lock);
    std::vector<int64_t> ids = outstanding();
    ids.push_back(id);
    write_outstanding(ids);
}
} // namespace detail

//-----------------------------------------------------------------------------
// The API
//-----------------------------------------------------------------------------

int64_t system_download(const SystemDownload& d)
{
    const char* why = backend::unavailable_reason();
    if (why && *why)
    {
        LOGE("system_download: %s", why);
        return 0;
    }
    const int64_t id = backend::system_download(d);
    if (id > 0)
        detail::remember_download(id);
    return id;
}

int64_t download(const Download& d)
{
    const char* why = backend::unavailable_reason();
    if (why && *why)
    {
        LOGE("download: %s", why);
        return 0;
    }
    if (d.url.empty() || d.path.empty())
        return 0;

    Job j;
    const int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::system_clock::now().time_since_epoch()).count();
    // Somewhere in [kAppDownloadBase, kAppDownloadEnd) that the clock picks,
    // then the first id after it that no download has: the same range a
    // .dil's int holds.
    const int64_t span = kAppDownloadEnd - kAppDownloadBase;
    j.id = kAppDownloadBase + (ms % span);
    for (int64_t tried = 0; tried < span && file_size(state_file(j.id)) >= 0; ++tried)
        j.id = j.id + 1 < kAppDownloadEnd ? j.id + 1 : kAppDownloadBase;
    j.url       = d.url;
    j.path      = absolute(d.path);
    j.title     = d.title;
    j.on_done   = d.on_done_task;
    j.unmetered = d.unmetered_only;
    j.headers   = d.headers;
    j.pins      = d.pins;
    write_state(j.id, DownloadState::Queued, 0, -1, j.path, "");

    Request q;
    q.task      = "dil.download";
    q.tag       = "dil.download:" + std::to_string(j.id);
    q.data      = encode(j);
    q.network   = true;
    q.unmetered = d.unmetered_only;
    if (!backend::schedule(q, q.tag))
    {
        write_state(j.id, DownloadState::Failed, 0, -1, j.path, "could not be scheduled");
        return 0;
    }
    detail::remember_download(j.id);
    return j.id;
}

DownloadStatus download_status(int64_t id)
{
    if (id >= kAppDownloadBase)
        return read_state(id);
    if (id > 0)
        return backend::system_status(id);
    return DownloadStatus{};
}

void cancel_download(int64_t id)
{
    if (id >= kAppDownloadBase)
    {
        const DownloadStatus s = read_state(id);
        backend::cancel("dil.download:" + std::to_string(id));
        if (!s.path.empty())
        {
            remove_file(s.path + ".part");
            remove_file(s.path + ".part.new");
            remove_file(s.path + ".part.meta");
        }
        write_state(id, DownloadState::Failed, 0, -1, s.path, "cancelled");
#if DIL_FEATURE_NOTIFICATIONS
        dil::notify::cancel(notify_id(id));
#endif
    }
    else if (id > 0)
        backend::system_cancel(id);
}

// What a .dil is handed: the id, when a DIL int holds it.
static int id_for_dil(int64_t id)
{
    if (id > 0 && id < kAppDownloadEnd)
        return (int)id;
    if (id != 0)
        LOGE("download: id %lld does not fit a .dil's int; answered as 0", (long long)id);
    return 0;
}

int download_simple(const std::string& url, const std::string& path, const std::string& title)
{
    Download d;
    d.url   = url;
    d.path  = path;
    d.title = title;
    return id_for_dil(download(d));
}

int system_download_simple(const std::string& url, const std::string& path, const std::string& title)
{
    SystemDownload d;
    d.url   = url;
    d.path  = path;
    d.title = title;
    return id_for_dil(system_download(d));
}

void set_download_hook(void (*hook)(const DownloadStatus& s))
{
    g_hook = hook;
    if (hook && !g_poll.active())
    {
        g_poll = dil::every(1000, [] { poll(); });
        dil::after(0, [] { poll(); });   // what ended while the app was away
    }
}

} // namespace work
} // namespace dil
