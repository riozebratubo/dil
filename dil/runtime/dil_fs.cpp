// dil::fs: see dil_fs.h. Win32 on Windows (wide calls, so a path is UTF-8
// whatever the code page), POSIX everywhere else. Each function stands on its
// own: an app links the ones it calls.
#include "dil/runtime/dil_fs.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(_WIN32)
#include "dil/runtime/dil_text.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace dil {
namespace fs {

namespace {

#if defined(_WIN32)
bool is_sep(char c) { return c == '/' || c == '\\'; }
#else
bool is_sep(char c) { return c == '/'; }
#endif

// How much of the front of `p` is its root: "/" (1), "C:\" (3), "C:" (2),
// "\\server\share" (all of that), nothing (0).
size_t root_len(std::string_view p)
{
#if defined(_WIN32)
    if (p.size() >= 2 && p[1] == ':' && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')))
        return p.size() >= 3 && is_sep(p[2]) ? 3 : 2;
    if (p.size() >= 2 && is_sep(p[0]) && is_sep(p[1]))
    {
        size_t i = 2;
        for (int part = 0; part < 2; ++part)
        {
            while (i < p.size() && !is_sep(p[i]))
                ++i;
            if (part == 0 && i < p.size())
                ++i;
        }
        return i;
    }
#endif
    return !p.empty() && is_sep(p[0]) ? 1 : 0;
}

// Where the last part of `p` starts and ends, trailing separators left off.
void last_part(std::string_view p, size_t& from, size_t& to)
{
    const size_t root = root_len(p);
    to = p.size();
    while (to > root && is_sep(p[to - 1]))
        --to;
    from = to;
    while (from > root && !is_sep(p[from - 1]))
        --from;
}

void say(std::string* err, const std::string& path, const std::string& why)
{
    if (err)
        *err = path + ": " + why;
}

#if defined(_WIN32)

// The path as a W call takes it: UTF-16, `\` for `/`, and the prefix that
// lifts the 260-character limit when it is long and absolute.
std::wstring wpath(const std::string& p)
{
    std::wstring w = text::wide(p);
    for (wchar_t& c : w)
        if (c == L'/')
            c = L'\\';
    if (w.size() >= 248 && w.compare(0, 4, L"\\\\?\\") != 0)
    {
        if (w.size() >= 3 && w[1] == L':' && w[2] == L'\\')
            w.insert(0, L"\\\\?\\");
        else if (w.compare(0, 2, L"\\\\") == 0)
            w = L"\\\\?\\UNC\\" + w.substr(2);
    }
    return w;
}

std::string last_error(DWORD code = GetLastError())
{
    wchar_t* text = nullptr;
    const DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                   FORMAT_MESSAGE_IGNORE_INSERTS,
                                   nullptr, code, 0, (LPWSTR)&text, 0, nullptr);
    std::string out;
    if (n && text)
    {
        size_t len = n;
        while (len && (text[len - 1] == L'\r' || text[len - 1] == L'\n' || text[len - 1] == L' ' ||
                       text[len - 1] == L'.'))
            --len;
        out = text::utf8(std::wstring_view(text, len));
    }
    if (text)
        LocalFree(text);
    if (out.empty())
        out = "error " + std::to_string((unsigned long)code);
    return out;
}

bool attrs_of(const std::string& path, WIN32_FILE_ATTRIBUTE_DATA& d)
{
    return GetFileAttributesExW(wpath(path).c_str(), GetFileExInfoStandard, &d) != 0;
}

// FILETIME (100 ns since 1601) as milliseconds since 1970.
int64_t unix_ms(const FILETIME& ft)
{
    const int64_t t = ((int64_t)ft.dwHighDateTime << 32) | (int64_t)ft.dwLowDateTime;
    return (t - 116444736000000000LL) / 10000;
}

FILE* open_file(const std::string& path, const wchar_t* mode)
{
    return _wfopen(wpath(path).c_str(), mode);
}
#define DIL_FS_MODE(m) L##m

bool to_disk(FILE* f) { return fflush(f) == 0 && _commit(_fileno(f)) == 0; }

#else

std::string last_error() { return strerror(errno); }

FILE* open_file(const std::string& path, const char* mode)
{
    return fopen(path.c_str(), mode);
}
#define DIL_FS_MODE(m) m

bool to_disk(FILE* f) { return fflush(f) == 0 && fsync(fileno(f)) == 0; }

int64_t unix_ms(const struct stat& st)
{
#if defined(__APPLE__)
    return (int64_t)st.st_mtimespec.tv_sec * 1000 + st.st_mtimespec.tv_nsec / 1000000;
#else
    return (int64_t)st.st_mtim.tv_sec * 1000 + st.st_mtim.tv_nsec / 1000000;
#endif
}

#endif

template <class Mode>
bool write_as(const std::string& path, std::string_view data, const Mode* mode, bool sync, std::string* err)
{
    FILE* f = open_file(path, mode);
    if (!f)
    {
        say(err, path, last_error());
        return false;
    }
    bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
    if (ok && sync)
        ok = to_disk(f);
    if (!ok)
        say(err, path, last_error());
    if (fclose(f) != 0 && ok)
    {
        say(err, path, last_error());
        ok = false;
    }
    return ok;
}

} // namespace

//-----------------------------------------------------------------------------
// Paths, as text
//-----------------------------------------------------------------------------

bool is_absolute(std::string_view path)
{
#if defined(_WIN32)
    if (path.size() >= 3 && path[1] == ':' && is_sep(path[2]))
        return true;
#endif
    return !path.empty() && is_sep(path[0]);
}

std::string join(std::string_view dir, std::string_view name)
{
    if (dir.empty() || is_absolute(name))
        return std::string(name);
    if (name.empty())
        return std::string(dir);
    std::string out(dir);
    if (!is_sep(out.back()))
    {
#if defined(_WIN32)
        // As the folder is written: `/` only when it is and `\` is not.
        const bool slashes = dir.find('/') != std::string_view::npos && dir.find('\\') == std::string_view::npos;
        out += slashes ? '/' : '\\';
#else
        out += '/';
#endif
    }
    out += name;
    return out;
}

std::string parent(std::string_view path)
{
    const size_t root = root_len(path);
    size_t       from = 0, to = 0;
    last_part(path, from, to);
    if (from == root)
        return std::string(path.substr(0, root));
    size_t end = from;
    while (end > root && is_sep(path[end - 1]))
        --end;
    return std::string(path.substr(0, end));
}

std::string file_name(std::string_view path)
{
    size_t from = 0, to = 0;
    last_part(path, from, to);
    return std::string(path.substr(from, to - from));
}

std::string extension(std::string_view path)
{
    size_t from = 0, to = 0;
    last_part(path, from, to);
    const std::string_view name = path.substr(from, to - from);
    const size_t           dot  = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || name == "..")
        return std::string();
    return std::string(name.substr(dot));
}

std::string stem(std::string_view path)
{
    size_t from = 0, to = 0;
    last_part(path, from, to);
    const std::string_view name = path.substr(from, to - from);
    const size_t           dot  = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || name == "..")
        return std::string(name);
    return std::string(name.substr(0, dot));
}

//-----------------------------------------------------------------------------
// Asking
//-----------------------------------------------------------------------------

#if defined(_WIN32)

bool exists(const std::string& path)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    return attrs_of(path, d);
}

bool is_folder(const std::string& path)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    return attrs_of(path, d) && (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool is_file(const std::string& path)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    return attrs_of(path, d) && (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

int64_t size(const std::string& path)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!attrs_of(path, d) || (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        return -1;
    return ((int64_t)d.nFileSizeHigh << 32) | (int64_t)d.nFileSizeLow;
}

int64_t modified(const std::string& path)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    return attrs_of(path, d) ? unix_ms(d.ftLastWriteTime) : 0;
}

#else

bool exists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 || lstat(path.c_str(), &st) == 0;
}

bool is_folder(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool is_file(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && !S_ISDIR(st.st_mode);
}

int64_t size(const std::string& path)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0 || S_ISDIR(st.st_mode))
        return -1;
    return (int64_t)st.st_size;
}

int64_t modified(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? unix_ms(st) : 0;
}

#endif

//-----------------------------------------------------------------------------
// Folders
//-----------------------------------------------------------------------------

std::vector<Entry> list(const std::string& folder, bool* ok, std::string* err)
{
    std::vector<Entry> out;
    if (ok)
        *ok = false;
#if defined(_WIN32)
    WIN32_FIND_DATAW fd;
    const HANDLE     h = FindFirstFileExW(wpath(join(folder, "*")).c_str(), FindExInfoBasic, &fd,
                                          FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE)
    {
        // A drive's root with nothing in it finds no file; a folder always
        // finds its own "." first.
        if (GetLastError() == ERROR_FILE_NOT_FOUND && is_folder(folder))
        {
            if (ok)
                *ok = true;
        }
        else
            say(err, folder, last_error());
        return out;
    }
    do
    {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0)
            continue;
        Entry e;
        e.name     = text::utf8(fd.cFileName);
        e.folder   = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        e.size     = e.folder ? 0 : (((int64_t)fd.nFileSizeHigh << 32) | (int64_t)fd.nFileSizeLow);
        e.modified = unix_ms(fd.ftLastWriteTime);
        out.push_back(std::move(e));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#else
    DIR* d = opendir(folder.c_str());
    if (!d)
    {
        say(err, folder, last_error());
        return out;
    }
    while (const struct dirent* de = readdir(d))
    {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        Entry e;
        e.name = de->d_name;
        const std::string path = join(folder, e.name);
        struct stat       st;
        if (stat(path.c_str(), &st) == 0 || lstat(path.c_str(), &st) == 0)   // a link that leads nowhere: itself
        {
            e.folder   = S_ISDIR(st.st_mode);
            e.size     = e.folder ? 0 : (int64_t)st.st_size;
            e.modified = unix_ms(st);
        }
        out.push_back(std::move(e));
    }
    closedir(d);
#endif
    if (ok)
        *ok = true;
    return out;
}

bool make_folders(const std::string& path, std::string* err)
{
    if (path.empty())
    {
        say(err, path, "no path");
        return false;
    }
    if (is_folder(path))
        return true;
    // The folders above it first; a root is as far up as it goes.
    const std::string up = parent(path);
    if (!up.empty() && up.size() < path.size() && !is_folder(up) && !make_folders(up, err))
        return false;
#if defined(_WIN32)
    if (CreateDirectoryW(wpath(path).c_str(), nullptr) || is_folder(path))   // made meanwhile by another: fine
        return true;
#else
    if (mkdir(path.c_str(), 0777) == 0 || is_folder(path))
        return true;
#endif
    say(err, path, last_error());
    return false;
}

std::string temp_folder()
{
#if defined(_WIN32)
    wchar_t     buf[MAX_PATH + 2];
    const DWORD n = GetTempPathW(MAX_PATH + 1, buf);
    std::string out = n && n <= MAX_PATH ? text::utf8(std::wstring_view(buf, n)) : std::string("C:\\Windows\\Temp");
#else
    const char* env = getenv("TMPDIR");
    std::string out = env && *env ? env : "/tmp";
#endif
    while (out.size() > root_len(out) && is_sep(out.back()))
        out.pop_back();
    return out;
}

//-----------------------------------------------------------------------------
// Files
//-----------------------------------------------------------------------------

bool read_file(const std::string& path, std::string& out, std::string* err)
{
    out.clear();
    FILE* f = open_file(path, DIL_FS_MODE("rb"));
    if (!f)
    {
        say(err, path, last_error());
        return false;
    }
    // In pieces, growing: a size asked for first is wrong for what is still
    // being written, and for the files a system makes up as they are read.
    size_t got = 0;
    for (;;)
    {
        const size_t room = got < 65536 ? 65536 : got;
        out.resize(got + room);
        const size_t n = fread(&out[got], 1, room, f);
        got += n;
        if (n < room)
            break;
    }
    const bool bad = ferror(f) != 0;
    if (bad)
        say(err, path, last_error());
    fclose(f);
    out.resize(bad ? 0 : got);
    out.shrink_to_fit();
    return !bad;
}

bool write_file(const std::string& path, std::string_view data, std::string* err)
{
    return write_as(path, data, DIL_FS_MODE("wb"), false, err);
}

bool append_file(const std::string& path, std::string_view data, std::string* err)
{
    return write_as(path, data, DIL_FS_MODE("ab"), false, err);
}

bool replace_file(const std::string& path, std::string_view data, std::string* err)
{
    const std::string beside = path + ".new~";
    if (!write_as(beside, data, DIL_FS_MODE("wb"), true, err))
    {
        remove(beside);
        return false;
    }
    if (!rename(beside, path, err))
    {
        remove(beside);
        return false;
    }
    return true;
}

bool copy_file(const std::string& from, const std::string& to, bool overwrite, std::string* err)
{
#if defined(_WIN32)
    if (CopyFileW(wpath(from).c_str(), wpath(to).c_str(), overwrite ? FALSE : TRUE))
        return true;
    say(err, to, last_error());
    return false;
#else
    const int in = open(from.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0)
    {
        say(err, from, last_error());
        return false;
    }
    struct stat st;
    const mode_t mode = fstat(in, &st) == 0 ? (st.st_mode & 0777) : 0666;
    const int out = open(to.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC | (overwrite ? O_TRUNC : O_EXCL), mode);
    if (out < 0)
    {
        say(err, to, last_error());
        close(in);
        return false;
    }
    bool ok = true;
    std::vector<char> buf(65536);
    for (;;)
    {
        const ssize_t n = read(in, buf.data(), buf.size());
        if (n == 0)
            break;
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            say(err, from, last_error());
            ok = false;
            break;
        }
        ssize_t done = 0;
        while (ok && done < n)
        {
            const ssize_t w = write(out, buf.data() + done, (size_t)(n - done));
            if (w < 0)
            {
                if (errno == EINTR)
                    continue;
                say(err, to, last_error());
                ok = false;
            }
            else
                done += w;
        }
        if (!ok)
            break;
    }
    close(in);
    if (close(out) != 0 && ok)
    {
        say(err, to, last_error());
        ok = false;
    }
    return ok;
#endif
}

bool rename(const std::string& from, const std::string& to, std::string* err)
{
#if defined(_WIN32)
    if (MoveFileExW(wpath(from).c_str(), wpath(to).c_str(), MOVEFILE_REPLACE_EXISTING))
        return true;
#else
    if (::rename(from.c_str(), to.c_str()) == 0)
        return true;
#endif
    say(err, from, last_error());
    return false;
}

bool remove(const std::string& path, std::string* err)
{
#if defined(_WIN32)
    const std::wstring w = wpath(path);
    const DWORD        a = GetFileAttributesW(w.c_str());
    if (a == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND || code == ERROR_INVALID_NAME)
            return true;
        say(err, path, last_error(code));
        return false;
    }
    // A read-only file is deleted as any other is elsewhere.
    if (a & FILE_ATTRIBUTE_READONLY)
        SetFileAttributesW(w.c_str(), a & ~(DWORD)FILE_ATTRIBUTE_READONLY);
    if ((a & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(w.c_str()) : DeleteFileW(w.c_str()))
        return true;
    const DWORD code = GetLastError();
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
        return true;
    say(err, path, last_error(code));
    return false;
#else
    struct stat st;
    if (lstat(path.c_str(), &st) != 0)
    {
        if (errno == ENOENT || errno == ENOTDIR)
            return true;
        say(err, path, last_error());
        return false;
    }
    if ((S_ISDIR(st.st_mode) ? rmdir(path.c_str()) : unlink(path.c_str())) == 0 || errno == ENOENT)
        return true;
    say(err, path, last_error());
    return false;
#endif
}

bool remove_all(const std::string& path, std::string* err)
{
    // A real folder (not a link to one, which is removed as the link it is):
    // what it holds first.
    bool folder = false;
#if defined(_WIN32)
    const DWORD a = GetFileAttributesW(wpath(path).c_str());
    folder = a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
#else
    struct stat st;
    folder = lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
    if (folder)
    {
        bool listed = false;
        const std::vector<Entry> inside = list(path, &listed, err);
        if (!listed)
            return false;
        bool ok = true;
        for (const Entry& e : inside)
            ok = remove_all(join(path, e.name), ok ? err : nullptr) && ok;   // the first failure is the one said
        if (!ok)
            return false;
    }
    return remove(path, err);
}

} // namespace fs
} // namespace dil
