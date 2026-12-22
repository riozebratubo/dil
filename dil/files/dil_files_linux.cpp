// dil::files on Linux and the Mac: readdir and fstatat for the scan; the
// freedesktop Trash specification for Linux's trash, the Finder's
// (dil_files_trash_apple.mm) for the Mac's (D92 stage 4). See dil_files.h.
//
// rdil: rdil-files's lib.rs, the Linux-and-Mac imp.

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "dil/files/dil_files.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace dil {
namespace files {

namespace {

std::string error_text(int code) { return strerror(code); }

int64_t ns_of(const timespec& t) { return (int64_t)t.tv_sec * 1000000000LL + t.tv_nsec; }

// A stat's access and change times: st_atim / st_mtim on Linux, st_atimespec /
// st_mtimespec on the Mac.
#if defined(__APPLE__)
const timespec& atim_of(const struct stat& st) { return st.st_atimespec; }
const timespec& mtim_of(const struct stat& st) { return st.st_mtimespec; }
#else
const timespec& atim_of(const struct stat& st) { return st.st_atim; }
const timespec& mtim_of(const struct stat& st) { return st.st_mtim; }
#endif

#ifndef O_NOATIME
#define O_NOATIME 0   // (the Mac has none)
#endif

timespec ts_of(int64_t ns)
{
    timespec t;
    t.tv_sec  = (time_t)(ns / 1000000000LL);
    t.tv_nsec = (long)(ns % 1000000000LL);
    if (t.tv_nsec < 0)
    {
        t.tv_nsec += 1000000000L;
        t.tv_sec -= 1;
    }
    return t;
}

// Looking is not touching. O_NOATIME is only for the file's owner (or root):
// anyone else gets EPERM and reads it the ordinary way.
int open_reading(const char* path)
{
    int fd = ::open(path, O_RDONLY | O_CLOEXEC | O_NOATIME);
    if (fd < 0 && errno == EPERM)
        fd = ::open(path, O_RDONLY | O_CLOEXEC);
    return fd;
}

// The Mac has no O_NOATIME, and a read there moves the access time: note it when the file is opened, put it back
// before the close. A file someone else owns keeps what the read made of it (futimens says no).
#if defined(__APPLE__)
struct KeepAccessTime
{
    timespec at{};
    bool     have = false;
    explicit KeepAccessTime(int fd)
    {
        struct stat st;
        if (::fstat(fd, &st) == 0)
        {
            at   = st.st_atimespec;
            have = true;
        }
    }
    void restore(int fd) const
    {
        if (!have)
            return;
        const timespec times[2] = { at, { 0, UTIME_OMIT } };
        (void)::futimens(fd, times);
    }
};
#else
struct KeepAccessTime
{
    explicit KeepAccessTime(int) {}
    void restore(int) const {}
};
#endif

// Every folder of `path`, as mkdir -p. True when the folder is there afterwards.
bool make_dirs(const std::string& path, mode_t mode)
{
    for (size_t i = 1; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '/')
        {
            const std::string part = path.substr(0, i);
            if (::mkdir(part.c_str(), mode) != 0 && errno != EEXIST)
                return false;
        }
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

} // namespace

//-----------------------------------------------------------------------------
// Paths
//-----------------------------------------------------------------------------

Kind kind(const std::string& path, int64_t* mtime)
{
    struct stat st;
    if (path.empty() || ::stat(path.c_str(), &st) != 0)
        return Kind::Missing;
    if (mtime)
        *mtime = ns_of(mtim_of(st));
    return S_ISDIR(st.st_mode) ? Kind::Folder : Kind::File;
}

std::string absolute(std::string path)
{
    if (path.empty())
        return path;
    char cwd[4096];
    if (path[0] != '/' && ::getcwd(cwd, sizeof cwd))
        path = std::string(cwd) + "/" + path;
    // By the text alone, as Windows' GetFullPathName does: a link stays a link.
    std::vector<std::string> parts;
    size_t                   at = 0;
    while (at <= path.size())
    {
        size_t end = path.find('/', at);
        if (end == std::string::npos)
            end = path.size();
        const std::string part = path.substr(at, end - at);
        if (part == "..")
        {
            if (!parts.empty())
                parts.pop_back();
        }
        else if (!part.empty() && part != ".")
            parts.push_back(part);
        at = end + 1;
    }
    std::string out;
    for (const std::string& p : parts)
        out += "/" + p;
    return out.empty() ? std::string("/") : out;
}

bool is_symlink(const std::string& path)
{
    struct stat st;
    return ::lstat(path.c_str(), &st) == 0 && S_ISLNK(st.st_mode);
}

std::string parent(const std::string& path)
{
    const size_t s = path.find_last_of('/');
    if (s == std::string::npos)
        return {};
    return s == 0 ? std::string("/") : path.substr(0, s);
}

std::string file_name(const std::string& path)
{
    const size_t s = path.find_last_of('/');
    return s == std::string::npos ? path : path.substr(s + 1);
}

bool same_path(const std::string& a, const std::string& b) { return a == b; }

//-----------------------------------------------------------------------------
// Scanning
//-----------------------------------------------------------------------------

std::vector<Entry> scan(const std::string& root, int threads, NameFilter name_ok, EntryFilter entry_ok)
{
    std::mutex              mu;
    std::condition_variable cv;
    std::deque<std::string> dirs{ root };
    int                     busy = 0;
    std::vector<std::vector<Entry>> found((size_t)(threads < 1 ? 1 : threads));

    auto work = [&](std::vector<Entry>& mine) {
        for (;;)
        {
            std::string dir;
            {
                std::unique_lock<std::mutex> lk(mu);
                cv.wait(lk, [&] { return !dirs.empty() || busy == 0; });
                if (dirs.empty())
                    return;   // nothing queued and nobody listing: done
                dir = std::move(dirs.front());
                dirs.pop_front();
                ++busy;
            }
            std::vector<std::string> sub;
            const std::string base = !dir.empty() && dir.back() == '/' ? dir : dir + "/";
            if (DIR* d = ::opendir(dir.c_str()))
            {
                const int fd = ::dirfd(d);
                while (dirent* e = ::readdir(d))
                {
                    const char* n = e->d_name;
                    unsigned char type = e->d_type;
                    if (type == DT_UNKNOWN)
                    {
                        // Some file systems do not say: ask, without following a link.
                        struct stat l;
                        if (::fstatat(fd, n, &l, AT_SYMLINK_NOFOLLOW) != 0)
                            continue;
                        type = S_ISDIR(l.st_mode) ? DT_DIR : S_ISLNK(l.st_mode) ? DT_LNK : S_ISREG(l.st_mode) ? DT_REG : DT_FIFO;
                    }
                    if (type == DT_DIR)
                    {
                        if (n[0] != '.')   // also "." and ".."
                            sub.push_back(base + n);
                        continue;
                    }
                    if (type != DT_REG && type != DT_LNK)
                        continue;
                    const size_t len = ::strlen(n);
                    if (!name_ok(n, len))
                        continue;
                    // Follows a link to a file; a link to a folder is left out.
                    struct stat st;
                    if (::fstatat(fd, n, &st, 0) != 0 || !S_ISREG(st.st_mode))
                        continue;
                    Entry f;
                    f.path.reserve(base.size() + len);
                    f.path.append(base).append(n, len);
                    f.mtime = ns_of(mtim_of(st));
                    f.size  = (uint64_t)st.st_size;
                    if (entry_ok && !entry_ok(f))
                        continue;
                    mine.push_back(std::move(f));
                }
                ::closedir(d);
            }
            {
                std::lock_guard<std::mutex> lk(mu);
                for (std::string& s : sub)
                    dirs.push_back(std::move(s));
                --busy;
            }
            cv.notify_all();
        }
    };

    std::vector<std::thread> pool;
    for (size_t i = 1; i < found.size(); ++i)
        pool.emplace_back(work, std::ref(found[i]));
    work(found[0]);
    for (std::thread& t : pool)
        t.join();

    std::vector<Entry> all = std::move(found[0]);
    for (size_t i = 1; i < found.size(); ++i)
        for (Entry& e : found[i])
            all.push_back(std::move(e));
    return all;
}

//-----------------------------------------------------------------------------
// Reading and writing
//-----------------------------------------------------------------------------

bool read_all(const std::string& path, std::vector<uint8_t>& out, std::string& err, uint64_t max_bytes)
{
    out.clear();
    const int fd = open_reading(path.c_str());
    if (fd < 0)
    {
        err = error_text(errno);
        return false;
    }
    const KeepAccessTime keep(fd);
    struct stat st;
    bool ok = ::fstat(fd, &st) == 0;
    if (!ok)
        err = error_text(errno);
    else if ((uint64_t)st.st_size > max_bytes)
    {
        err = "the file is too large to read whole";
        ok  = false;
    }
    if (ok)
    {
        out.resize((size_t)st.st_size);
        size_t at = 0;
        while (at < out.size())
        {
            const ssize_t got = ::read(fd, out.data() + at, out.size() - at);
            if (got < 0 && errno == EINTR)
                continue;
            if (got < 0)
            {
                err = error_text(errno);
                ok  = false;
                break;
            }
            if (got == 0)
                break;
            at += (size_t)got;
        }
        out.resize(at);   // a file that shrank while read: what there was
    }
    keep.restore(fd);
    ::close(fd);
    return ok;
}

bool read_head(const std::string& path, void* buf, size_t n, size_t& got, std::string& err)
{
    got          = 0;
    const int fd = open_reading(path.c_str());
    if (fd < 0)
    {
        err = error_text(errno);
        return false;
    }
    const KeepAccessTime keep(fd);
    ssize_t r;
    do
        r = ::read(fd, buf, n);
    while (r < 0 && errno == EINTR);
    const bool ok = r >= 0;
    if (ok)
        got = (size_t)r;
    else
        err = error_text(errno);
    keep.restore(fd);
    ::close(fd);
    return ok;
}

bool get_meta(const std::string& path, Meta& out, std::string& err)
{
    struct stat st;
    if (::stat(path.c_str(), &st) != 0)
    {
        err = error_text(errno);
        return false;
    }
    out.created  = 0;   // nothing could put it back
    out.accessed = ns_of(atim_of(st));
    out.written  = ns_of(mtim_of(st));
    out.attrs    = (uint32_t)(st.st_mode & 07777);
    return true;
}

bool write_with_meta(const std::string& path, const void* data, size_t n, const Meta& meta, bool create, std::string& err,
                     WriteInfo* info)
{
    WriteInfo  local;
    WriteInfo& wi = info ? *info : local;
    wi            = WriteInfo();
    const int flags = O_WRONLY | O_CLOEXEC | (create ? O_CREAT : 0);
    int       fd    = ::open(path.c_str(), flags, (mode_t)(meta.attrs ? meta.attrs : 0644));
    if (fd < 0 && errno == EACCES)
    {
        // Read-only: writable for this write, the mode back with the rest at the end.
        struct stat st;
        if (::stat(path.c_str(), &st) == 0 && ::chmod(path.c_str(), (st.st_mode & 07777) | S_IWUSR) == 0)
        {
            fd = ::open(path.c_str(), flags, (mode_t)0644);
            if (fd < 0)
            {
                const int saved = errno;
                (void)::chmod(path.c_str(), st.st_mode & 07777);   // as it was: nothing was written
                errno = saved;
            }
        }
        else
            errno = EACCES;
    }
    if (fd < 0)
    {
        err = error_text(errno);
        return false;
    }
    wi.touched           = true;
    const uint8_t* bytes = (const uint8_t*)data;
    size_t         at    = 0;
    bool           ok    = true;
    while (at < n)
    {
        const ssize_t wrote = ::write(fd, bytes + at, n - at);
        if (wrote < 0 && errno == EINTR)
            continue;
        if (wrote <= 0)
        {
            err = error_text(wrote < 0 ? errno : EIO);
            ok  = false;
            break;
        }
        at += (size_t)wrote;
    }
    if (ok && ::ftruncate(fd, (off_t)n) != 0)
    {
        err = error_text(errno);
        ok  = false;
    }
    // On NFS, SMB or at a quota a write may only fail here: a caller frees its
    // copy on true, so true has to mean the bytes are there. A file system with
    // no fsync (EINVAL, ENOTSUP) has nothing to report.
    if (ok && ::fsync(fd) != 0 && errno != EINVAL && errno != ENOTSUP)
    {
        err = error_text(errno);
        ok  = false;
    }
    // The mode first: a change of mode does not move these two times. Both
    // need ownership, and a file someone else owns is still written: past this
    // point the content is done, and a failure here is only a note.
    if (meta.attrs && ::fchmod(fd, (mode_t)meta.attrs) != 0 && ok)
    {
        err           = error_text(errno);
        wi.meta_kept = false;
    }
    const timespec times[2] = { ts_of(meta.accessed), ts_of(meta.written) };
    if (ok && ::futimens(fd, times) != 0)
    {
        err           = error_text(errno);
        wi.meta_kept = false;
    }
    if (::close(fd) != 0 && errno != EINTR && ok)
    {
        err = error_text(errno);
        ok  = false;
    }
    return ok;
}

bool move_file(const std::string& from, const std::string& to, std::string& err)
{
    if (::rename(from.c_str(), to.c_str()) != 0)
    {
        err = error_text(errno);
        return false;
    }
    return true;
}

bool remove_file(const std::string& path, std::string& err)
{
    if (::unlink(path.c_str()) != 0 && errno != ENOENT)
    {
        err = error_text(errno);
        return false;
    }
    return true;
}

void set_hidden(const std::string&) {}
void show_again(const std::string&) {}

bool restore_meta(const std::string& path, const Meta& meta, std::string& err)
{
    if (meta.attrs && ::chmod(path.c_str(), (mode_t)meta.attrs) != 0)
    {
        err = error_text(errno);
        return false;
    }
    const timespec times[2] = { ts_of(meta.accessed), ts_of(meta.written) };
    if (::utimensat(AT_FDCWD, path.c_str(), times, 0) != 0)
    {
        err = error_text(errno);
        return false;
    }
    return true;
}

//-----------------------------------------------------------------------------
// The trash: https://specifications.freedesktop.org/trash-spec/
//-----------------------------------------------------------------------------

#if defined(__APPLE__)

// The Finder's: NSFileManager's trashItemAtURL (dil_files_trash_apple.mm), which
// names where the item went, so untrash() moves it back.
bool trash_apple(const std::string& path, std::string& went, std::string& err);

bool trash(const std::string& path, std::string& err, Trashed* out)
{
    Meta        meta;
    std::string went;
    if (!get_meta(path, meta, err) || !trash_apple(path, went, err))
        return false;
    if (out)
    {
        out->file = went;
        out->info.clear();
        out->meta = meta;
    }
    return true;
}

#else

namespace {

struct TrashDir
{
    std::string dir;        // holds files/ and info/
    std::string top;        // the volume's top: Path= is relative to it; empty for the home trash (absolute)
};

std::string home_trash()
{
    const char* xdg = ::getenv("XDG_DATA_HOME");
    if (xdg && xdg[0] == '/')
        return std::string(xdg) + "/Trash";
    const char* home = ::getenv("HOME");
    return home && home[0] ? std::string(home) + "/.local/share/Trash" : std::string();
}

bool usable(const std::string& dir, dev_t dev)
{
    if (!make_dirs(dir + "/files", 0700) || !make_dirs(dir + "/info", 0700))
        return false;
    struct stat st;
    return ::stat((dir + "/files").c_str(), &st) == 0 && st.st_dev == dev;
}

// A trash directory of this user's on a shared volume: made if it is not there,
// and refused if it is a link or someone else's, who could read what goes in it.
bool mine(const std::string& dir)
{
    if (::mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST)
        return false;
    struct stat st;
    return ::lstat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == ::getuid();
}

// The mount point holding `resolved` (no links in it), from the kernel's own
// list: the only way to tell a bind mount, whose device is the same as what is
// around it. Empty when the list cannot be read.
std::string mount_point_of(const std::string& resolved)
{
    FILE* f = ::fopen("/proc/self/mountinfo", "re");
    if (!f)
        return {};
    std::string best;
    char*       line = nullptr;
    size_t      cap  = 0;
    while (::getline(&line, &cap, f) > 0)
    {
        // "36 35 98:0 /root /mount/point rw ...": the fifth field, with spaces as \040.
        char* p = line;
        for (int i = 0; p && i < 4; ++i)
        {
            p = ::strchr(p, ' ');
            if (p)
                ++p;
        }
        char* e = p ? ::strchr(p, ' ') : nullptr;
        if (!e)
            continue;
        std::string m;
        for (char* c = p; c < e; ++c)
        {
            if (c[0] == '\\' && e - c >= 4)
            {
                m += (char)((c[1] - '0') * 64 + (c[2] - '0') * 8 + (c[3] - '0'));
                c += 3;
            }
            else
                m += *c;
        }
        const bool inside = m == "/" || (resolved.compare(0, m.size(), m) == 0 &&
                                         (resolved.size() == m.size() || resolved[m.size()] == '/'));
        if (inside && m.size() > best.size())
            best = m;
    }
    ::free(line);
    ::fclose(f);
    return best;
}

// The top of the volume `path` is on: its mount point; failing that, the
// highest folder still on device `dev`.
std::string volume_top(const std::string& path, dev_t dev)
{
    const std::string mounted = mount_point_of(path);
    if (!mounted.empty())
        return mounted;
    std::string at = parent(path);
    while (at.size() > 1)
    {
        const std::string up = parent(at);
        struct stat       st;
        if (up.empty() || ::stat(up.c_str(), &st) != 0 || st.st_dev != dev)
            break;
        at = up;
    }
    return at;
}

// Which trash takes a file on `dev`. Moving between devices would mean a copy
// that can fail halfway, so a trash on another device is not an option.
bool pick_trash(const std::string& path, dev_t dev, bool skip_home, TrashDir& out)
{
    const std::string home = skip_home ? std::string() : home_trash();
    if (!home.empty() && usable(home, dev))
    {
        out.dir = home;
        out.top.clear();
        return true;
    }
    const std::string top = volume_top(path, dev);
    const std::string uid = std::to_string((unsigned long)::getuid());
    // $topdir/.Trash/$uid, when an administrator made .Trash as the spec says:
    // a real folder (no link) with the sticky bit.
    const std::string shared = top + "/.Trash";
    struct stat       st;
    if (::lstat(shared.c_str(), &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & S_ISVTX) &&
        mine(shared + "/" + uid) && usable(shared + "/" + uid, dev))
    {
        out.dir = shared + "/" + uid;
        out.top = top;
        return true;
    }
    // $topdir/.Trash-$uid
    const std::string own = top + "/.Trash-" + uid;
    if (mine(own) && usable(own, dev))
    {
        out.dir = own;
        out.top = top;
        return true;
    }
    return false;
}

// RFC 2396 escaping, as the spec asks of Path=. The separators stay.
std::string escaped(const std::string& s)
{
    static const char kHex[] = "0123456789ABCDEF";
    std::string       out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s)
    {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-' ||
            c == '_' || c == '.' || c == '~')
            out += (char)c;
        else
        {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

bool write_fd(int fd, const std::string& s)
{
    size_t at = 0;
    while (at < s.size())
    {
        const ssize_t w = ::write(fd, s.data() + at, s.size() - at);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return false;
        at += (size_t)w;
    }
    return true;
}

// One try. `crossed`: the home trash turned out to be across a bind mount.
bool trash_once(const std::string& path, bool skip_home, std::string& err, Trashed* out, bool& crossed)
{
    crossed = false;
    struct stat st;
    if (::lstat(path.c_str(), &st) != 0)
    {
        err = error_text(errno);
        return false;
    }
    Meta meta;
    if (out && !get_meta(path, meta, err))
        return false;
    // The real folder it is in, for the volume's top and for Path=: the file
    // itself may be a link, and is trashed as one.
    std::string resolved = path;
    char        real_dir[4096];
    if (::realpath(parent(path).c_str(), real_dir))
        resolved = (::strcmp(real_dir, "/") == 0 ? std::string() : std::string(real_dir)) + "/" + file_name(path);
    TrashDir where;
    if (!pick_trash(resolved, st.st_dev, skip_home, where))
    {
        err = "this drive has no usable Trash; the file was left as it is";
        return false;
    }

    // What the trash lists it as: Path= relative to the volume's top, for a
    // trash on that volume, and absolute for the home trash.
    std::string shown = resolved;
    if (!where.top.empty() && where.top != "/" && shown.compare(0, where.top.size() + 1, where.top + "/") == 0)
        shown = shown.substr(where.top.size() + 1);
    else if (!where.top.empty() && where.top == "/")
        shown = shown.substr(1);

    char      date[32] = {};
    time_t    now      = ::time(nullptr);
    struct tm local;
    ::localtime_r(&now, &local);
    ::strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%S", &local);
    const std::string body = "[Trash Info]\nPath=" + escaped(shown) + "\nDeletionDate=" + date + "\n";

    // The name is claimed by creating its .trashinfo exclusively, as the spec
    // says, so two programs trashing the same name cannot collide.
    const std::string base = file_name(path);
    const size_t      dot  = base.find_last_of('.');
    const std::string stem = dot == std::string::npos || dot == 0 ? base : base.substr(0, dot);
    const std::string ext  = dot == std::string::npos || dot == 0 ? std::string() : base.substr(dot);
    std::string       name, info;
    for (int i = 1;; ++i)
    {
        name         = i == 1 ? base : stem + "." + std::to_string(i) + ext;
        info         = where.dir + "/info/" + name + ".trashinfo";
        const int fd = ::open(info.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd >= 0)
        {
            // A file of that name with no .trashinfo (left by a crash, or
            // another program midway) must not be replaced by the move below.
            struct stat taken;
            if (::lstat((where.dir + "/files/" + name).c_str(), &taken) == 0)
            {
                ::close(fd);
                ::unlink(info.c_str());
                continue;
            }
            const bool wrote = write_fd(fd, body);
            const int  saved = errno;
            ::close(fd);
            if (!wrote)
            {
                ::unlink(info.c_str());
                err = error_text(saved);
                return false;
            }
            break;
        }
        if (errno != EEXIST || i > 100000)
        {
            err = error_text(errno);
            return false;
        }
    }

    const std::string file = where.dir + "/files/" + name;
    if (::rename(path.c_str(), file.c_str()) != 0)
    {
        const int why = errno;
        err           = error_text(why);
        ::unlink(info.c_str());
        crossed = why == EXDEV && where.top.empty();
        return false;
    }
    if (out)
    {
        out->file = file;
        out->info = info;
        out->meta = meta;
    }
    return true;
}

} // namespace

bool trash(const std::string& path, std::string& err, Trashed* out)
{
    bool crossed = false;
    if (trash_once(path, false, err, out, crossed))
        return true;
    return crossed && trash_once(path, true, err, out, crossed);
}

#endif

bool untrash(const std::string& path, const Trashed& from, std::string& err)
{
    if (from.file.empty())
    {
        err = "where it went in the Trash is not known";
        return false;
    }
    struct stat st;
    if (::lstat(from.file.c_str(), &st) != 0)
    {
        err = "it is no longer in the Trash";
        return false;
    }
    // Its folder may have gone with something else deleted since.
    const std::string dir = parent(path);
    if (!dir.empty())
        make_dirs(dir, 0755);
    // By name, on the same volume: the bytes do not move. Whatever has the
    // name now is replaced.
    if (::rename(from.file.c_str(), path.c_str()) != 0)
    {
        err = error_text(errno);
        return false;
    }
    if (!from.info.empty())
        ::unlink(from.info.c_str());
    if (from.meta.attrs)
        (void)::chmod(path.c_str(), (mode_t)from.meta.attrs);
    const timespec times[2] = { ts_of(from.meta.accessed), ts_of(from.meta.written) };
    (void)::utimensat(AT_FDCWD, path.c_str(), times, 0);
    return true;
}

} // namespace files
} // namespace dil
