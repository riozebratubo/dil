// dil::files on Windows: FindFirstFileEx, the shell's IFileOperation for the
// Recycle Bin. See dil_files.h.

#include "dil/files/dil_files.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <sddl.h>

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <cwchar>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

namespace dil {
namespace files {

namespace {

std::wstring widen(const std::string& s)
{
    if (s.empty())
        return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w, size_t len)
{
    if (!len)
        return {};
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, (int)len, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, (int)len, &s[0], n, nullptr, nullptr);
    return s;
}

std::string narrow(const std::wstring& w) { return narrow(w.data(), w.size()); }

// What the file APIs are handed: past MAX_PATH, the \\?\ form.
std::wstring api_path(const std::wstring& p_in)
{
    if (p_in.size() < 240 || p_in.compare(0, 4, L"\\\\?\\") == 0)
        return p_in;
    // Nothing normalises a \\?\ path: a forward slash, a "." or a ".." in it
    // names nothing, and a relative one is no path at all. So it is made what
    // the short form would have been taken for first (the wide call has no
    // MAX_PATH limit), and the slashes turned for what that leaves as it was.
    std::wstring p = p_in;
    if (const DWORD need = ::GetFullPathNameW(p_in.c_str(), 0, nullptr, nullptr))
    {
        std::wstring full((size_t)need, L'\0');
        const DWORD  got = ::GetFullPathNameW(p_in.c_str(), need, &full[0], nullptr);
        if (got && got < need)
        {
            full.resize(got);
            p.swap(full);
        }
    }
    std::replace(p.begin(), p.end(), L'/', L'\\');
    if (p.compare(0, 2, L"\\\\") == 0)
        return L"\\\\?\\UNC\\" + p.substr(2);
    return L"\\\\?\\" + p;
}

int64_t ft64(const FILETIME& f) { return (int64_t)((uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime); }
FILETIME ft(int64_t v) { return FILETIME{ (DWORD)v, (DWORD)((uint64_t)v >> 32) }; }

std::string error_text(DWORD code)
{
    wchar_t* buf = nullptr;
    const DWORD n = ::FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                         FORMAT_MESSAGE_IGNORE_INSERTS,
                                     nullptr, code, 0, (LPWSTR)&buf, 0, nullptr);
    std::wstring w = n && buf ? std::wstring(buf, n) : L"error " + std::to_wstring(code);
    if (buf)
        ::LocalFree(buf);
    while (!w.empty() && (w.back() == L'\n' || w.back() == L'\r' || w.back() == L' ' || w.back() == L'.'))
        w.pop_back();
    return narrow(w);
}

const DWORD kSettable = FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_ARCHIVE |
                        FILE_ATTRIBUTE_NOT_CONTENT_INDEXED | FILE_ATTRIBUTE_TEMPORARY | FILE_ATTRIBUTE_OFFLINE;

const DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

// A handle for reading, told to leave the last-access time alone when it has
// the right to (all ones: SetFileTime's "do not update").
HANDLE open_reading(const std::wstring& ap, DWORD flags)
{
    HANDLE h = ::CreateFileW(ap.c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING, flags, nullptr);
    if (h != INVALID_HANDLE_VALUE)
    {
        const FILETIME keep{ 0xFFFFFFFFu, 0xFFFFFFFFu };
        ::SetFileTime(h, nullptr, &keep, nullptr);
        return h;
    }
    return ::CreateFileW(ap.c_str(), GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING, flags, nullptr);
}

} // namespace

//-----------------------------------------------------------------------------
// Paths
//-----------------------------------------------------------------------------

Kind kind(const std::string& path, int64_t* mtime)
{
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (path.empty() || !::GetFileAttributesExW(api_path(widen(path)).c_str(), GetFileExInfoStandard, &a))
        return Kind::Missing;
    if (mtime)
        *mtime = ft64(a.ftLastWriteTime);
    return (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? Kind::Folder : Kind::File;
}

std::string absolute(std::string path)
{
    std::wstring p = widen(path);
    while (!p.empty() && (p.back() == L'"' || p.back() == L' '))
        p.pop_back();
    if (p.empty())
        return {};
    DWORD need = ::GetFullPathNameW(p.c_str(), 0, nullptr, nullptr);
    if (need)
    {
        std::wstring out((size_t)need, L'\0');
        const DWORD got = ::GetFullPathNameW(p.c_str(), need, &out[0], nullptr);
        if (got && got < need)
        {
            out.resize(got);
            p.swap(out);
        }
    }
    // "D:\pics\" -> "D:\pics"; "D:\" stays.
    while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
        p.pop_back();
    return narrow(p);
}

std::string parent(const std::string& path)
{
    const size_t s = path.find_last_of("\\/");
    if (s == std::string::npos)
        return {};
    std::string d = path.substr(0, s);
    if (d.size() == 2 && d[1] == ':')
        d += '\\';
    return d;
}

std::string file_name(const std::string& path)
{
    const size_t s = path.find_last_of("\\/");
    return s == std::string::npos ? path : path.substr(s + 1);
}

bool is_symlink(const std::string& path)
{
    // Only a real symlink: OneDrive's placeholders are reparse points too.
    WIN32_FIND_DATAW fd;
    HANDLE           h = ::FindFirstFileExW(api_path(widen(path)).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    ::FindClose(h);
    return (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && fd.dwReserved0 == IO_REPARSE_TAG_SYMLINK;
}

bool same_path(const std::string& a, const std::string& b)
{
    // Ordinal, ignoring case the way the file system does (its upcase table),
    // not the C library's locale tables, which disagree past ASCII.
    return ::CompareStringOrdinal(widen(a).c_str(), -1, widen(b).c_str(), -1, TRUE) == CSTR_EQUAL;
}

//-----------------------------------------------------------------------------
// Scanning
//-----------------------------------------------------------------------------

std::vector<Entry> scan(const std::string& root, int threads, NameFilter name_ok, EntryFilter entry_ok)
{
    std::mutex               mu;
    std::condition_variable  cv;
    std::deque<std::wstring> dirs{ widen(root) };
    int                      busy = 0;
    std::vector<std::vector<Entry>> found((size_t)(threads < 1 ? 1 : threads));

    auto work = [&](std::vector<Entry>& mine) {
        for (;;)
        {
            std::wstring dir;
            {
                std::unique_lock<std::mutex> lk(mu);
                cv.wait(lk, [&] { return !dirs.empty() || busy == 0; });
                if (dirs.empty())
                    return;   // nothing queued and nobody listing: done
                dir = std::move(dirs.front());
                dirs.pop_front();
                ++busy;
            }
            std::vector<std::wstring> sub;
            const std::wstring base = !dir.empty() && dir.back() == L'\\' ? dir : dir + L"\\";
            const std::string  base8 = narrow(base);
            WIN32_FIND_DATAW   fd;
            HANDLE h = ::FindFirstFileExW(api_path(base + L"*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                                          nullptr, FIND_FIRST_EX_LARGE_FETCH);
            if (h != INVALID_HANDLE_VALUE)
            {
                do
                {
                    const wchar_t* n = fd.cFileName;
                    const DWORD    at = fd.dwFileAttributes;
                    if (at & FILE_ATTRIBUTE_DIRECTORY)
                    {
                        if ((n[0] == L'.' && n[1] == 0) || (n[0] == L'.' && n[1] == L'.' && n[2] == 0))
                            continue;
                        if (at & FILE_ATTRIBUTE_REPARSE_POINT)
                            continue;   // junctions, links: could loop or leave the tree
                        if ((at & FILE_ATTRIBUTE_HIDDEN) && (at & FILE_ATTRIBUTE_SYSTEM))
                            continue;   // $RECYCLE.BIN, System Volume Information
                        sub.push_back(base + n);
                        continue;
                    }
                    // cFileName is at most MAX_PATH UTF-16 units: this always fits.
                    char      name[MAX_PATH * 3 + 1];
                    const int len = ::WideCharToMultiByte(CP_UTF8, 0, n, -1, name, (int)sizeof name, nullptr, nullptr);
                    if (len <= 1 || !name_ok(name, (size_t)len - 1))
                        continue;
                    Entry e;
                    e.path.reserve(base8.size() + (size_t)len - 1);
                    e.path.append(base8).append(name, (size_t)len - 1);
                    e.mtime = ft64(fd.ftLastWriteTime);
                    e.size  = (uint64_t)fd.nFileSizeHigh << 32 | fd.nFileSizeLow;
                    if (entry_ok && !entry_ok(e))
                        continue;
                    mine.push_back(std::move(e));
                } while (::FindNextFileW(h, &fd));
                ::FindClose(h);
            }
            {
                std::lock_guard<std::mutex> lk(mu);
                for (std::wstring& s : sub)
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
    HANDLE h = open_reading(api_path(widen(path)), FILE_FLAG_SEQUENTIAL_SCAN);
    if (h == INVALID_HANDLE_VALUE)
    {
        err = error_text(::GetLastError());
        return false;
    }
    LARGE_INTEGER size{};
    bool ok = ::GetFileSizeEx(h, &size) != 0;
    if (!ok)
        err = error_text(::GetLastError());
    else if ((uint64_t)size.QuadPart > max_bytes)
    {
        err = "the file is too large to read whole";
        ok  = false;
    }
    if (ok)
    {
        out.resize((size_t)size.QuadPart);
        size_t at = 0;
        while (at < out.size())
        {
            DWORD got = 0;
            const DWORD want = (DWORD)std::min<size_t>(out.size() - at, (size_t)1 << 30);
            if (!::ReadFile(h, out.data() + at, want, &got, nullptr))
            {
                err = error_text(::GetLastError());
                ok  = false;
                break;
            }
            if (got == 0)
                break;
            at += got;
        }
        out.resize(at);   // a file that shrank while read: what there was
    }
    ::CloseHandle(h);
    return ok;
}

bool read_head(const std::string& path, void* buf, size_t n, size_t& got, std::string& err)
{
    got      = 0;
    HANDLE h = open_reading(api_path(widen(path)), 0);
    if (h == INVALID_HANDLE_VALUE)
    {
        err = error_text(::GetLastError());
        return false;
    }
    DWORD      r  = 0;
    const bool ok = ::ReadFile(h, buf, (DWORD)n, &r, nullptr) != 0;
    if (!ok)
        err = error_text(::GetLastError());
    got = r;
    ::CloseHandle(h);
    return ok;
}

bool get_meta(const std::string& path, Meta& out, std::string& err)
{
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!::GetFileAttributesExW(api_path(widen(path)).c_str(), GetFileExInfoStandard, &a))
    {
        err = error_text(::GetLastError());
        return false;
    }
    out.created  = ft64(a.ftCreationTime);
    out.accessed = ft64(a.ftLastAccessTime);
    out.written  = ft64(a.ftLastWriteTime);
    out.attrs    = a.dwFileAttributes & kSettable;
    return true;
}

bool write_with_meta(const std::string& path, const void* data, size_t n, const Meta& meta, bool create, std::string& err,
                     WriteInfo* info)
{
    WriteInfo  local;
    WriteInfo& wi = info ? *info : local;
    wi            = WriteInfo();
    const std::wstring ap = api_path(widen(path));
    // READONLY would refuse the write: off now, back with the rest at the end.
    const DWORD now = ::GetFileAttributesW(ap.c_str());
    if (now != INVALID_FILE_ATTRIBUTES && (now & FILE_ATTRIBUTE_READONLY))
        ::SetFileAttributesW(ap.c_str(), now & kSettable & ~FILE_ATTRIBUTE_READONLY);
    bool   ok = false;
    HANDLE h  = ::CreateFileW(ap.c_str(), GENERIC_WRITE, kShareAll, nullptr, create ? OPEN_ALWAYS : OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        err = error_text(::GetLastError());
    else
    {
        wi.touched           = true;
        const uint8_t* bytes = (const uint8_t*)data;
        size_t         at    = 0;
        while (at < n)
        {
            DWORD wrote = 0;
            const DWORD chunk = (DWORD)std::min<size_t>(n - at, (size_t)1 << 30);
            if (!::WriteFile(h, bytes + at, chunk, &wrote, nullptr) || wrote == 0)
                break;
            at += wrote;
        }
        const FILETIME c = ft(meta.created), a = ft(meta.accessed), w = ft(meta.written);
        // Flushed before it can answer true: a caller frees its copy on that,
        // and on a network drive a write may only fail here.
        if (at != n || !::SetEndOfFile(h) || !::FlushFileBuffers(h))
            err = error_text(::GetLastError());
        else
        {
            ok = true;
            // Written through this handle, then stamped through it: nothing
            // after the stamp touches the times.
            if (!::SetFileTime(h, &c, &a, &w))
            {
                err           = error_text(::GetLastError());
                wi.meta_kept = false;
            }
        }
        ::CloseHandle(h);
    }
    if (!::SetFileAttributesW(ap.c_str(), meta.attrs ? meta.attrs : FILE_ATTRIBUTE_NORMAL) && ok && wi.meta_kept)
    {
        err           = error_text(::GetLastError());
        wi.meta_kept = false;
    }
    return ok;
}

bool move_file(const std::string& from, const std::string& to, std::string& err)
{
    const std::wstring f = api_path(widen(from)), t = api_path(widen(to));
    // A read-only file with the name would refuse the replacing.
    const DWORD now = ::GetFileAttributesW(t.c_str());
    if (now != INVALID_FILE_ATTRIBUTES && (now & FILE_ATTRIBUTE_READONLY))
        ::SetFileAttributesW(t.c_str(), now & kSettable & ~FILE_ATTRIBUTE_READONLY);
    if (!::MoveFileExW(f.c_str(), t.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        err = error_text(::GetLastError());
        return false;
    }
    return true;
}

bool remove_file(const std::string& path, std::string& err)
{
    const std::wstring p   = api_path(widen(path));
    const DWORD        now = ::GetFileAttributesW(p.c_str());
    if (now == INVALID_FILE_ATTRIBUTES)
        return true;
    if (now & FILE_ATTRIBUTE_READONLY)
        ::SetFileAttributesW(p.c_str(), now & kSettable & ~FILE_ATTRIBUTE_READONLY);
    if (!::DeleteFileW(p.c_str()))
    {
        err = error_text(::GetLastError());
        return false;
    }
    return true;
}

void set_hidden(const std::string& path)
{
    const std::wstring p   = api_path(widen(path));
    const DWORD        now = ::GetFileAttributesW(p.c_str());
    if (now != INVALID_FILE_ATTRIBUTES)
        ::SetFileAttributesW(p.c_str(), (now & kSettable) | FILE_ATTRIBUTE_HIDDEN);
}

void show_again(const std::string& path)
{
    const std::wstring p   = api_path(widen(path));
    const DWORD        now = ::GetFileAttributesW(p.c_str());
    if (now != INVALID_FILE_ATTRIBUTES)
    {
        const DWORD next = now & kSettable & ~(DWORD)FILE_ATTRIBUTE_HIDDEN;
        ::SetFileAttributesW(p.c_str(), next ? next : FILE_ATTRIBUTE_NORMAL);
    }
}

bool restore_meta(const std::string& path, const Meta& meta, std::string& err)
{
    const std::wstring p = api_path(widen(path));
    HANDLE h = ::CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        err = error_text(::GetLastError());
        return false;
    }
    const FILETIME c = ft(meta.created), a = ft(meta.accessed), w = ft(meta.written);
    const bool     ok = ::SetFileTime(h, &c, &a, &w) != 0;
    if (!ok)
        err = error_text(::GetLastError());
    ::CloseHandle(h);
    ::SetFileAttributesW(p.c_str(), meta.attrs ? meta.attrs : FILE_ATTRIBUTE_NORMAL);
    return ok;
}

//-----------------------------------------------------------------------------
// The Recycle Bin
//-----------------------------------------------------------------------------

namespace {

// COM for the length of one call. A thread that already has its apartment
// answers S_FALSE, which still owes an uninitialise; RPC_E_CHANGED_MODE (an
// apartment of the other kind, which serves as well) is a failure and owes none.
struct ComScope
{
    HRESULT hr;
    ComScope() : hr(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)) {}
    ~ComScope()
    {
        if (SUCCEEDED(hr))
            ::CoUninitialize();
    }
};

// Refuses a delete the shell could not put in the Recycle Bin (a network
// share, a drive with the bin turned off): without it, FOFX_RECYCLEONDELETE
// with no UI would delete it for good.
class RecycleOnly : public IFileOperationProgressSink
{
public:
    bool         refused = false;
    std::wstring in_bin;   // the $R file the item became, as the shell says

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override
    {
        if (riid == IID_IUnknown || riid == __uuidof(IFileOperationProgressSink))
        {
            *out = static_cast<IFileOperationProgressSink*>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }

    HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem*) override
    {
        if (!(flags & TSF_DELETE_RECYCLE_IF_POSSIBLE))
        {
            refused = true;
            return E_ABORT;
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem*, HRESULT hr, IShellItem* made) override
    {
        PWSTR p = nullptr;
        if (SUCCEEDED(hr) && made && SUCCEEDED(made->GetDisplayName(SIGDN_FILESYSPATH, &p)) && p)
        {
            in_bin = p;
            ::CoTaskMemFree(p);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override
    {
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }
};

// "S-1-5-21-...": the folder of this user's own bin on each drive.
std::wstring user_sid()
{
    std::wstring out;
    HANDLE       tok = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &tok))
        return out;
    DWORD need = 0;
    ::GetTokenInformation(tok, TokenUser, nullptr, 0, &need);
    std::vector<uint8_t> buf(need ? need : 1);
    LPWSTR               text = nullptr;
    if (::GetTokenInformation(tok, TokenUser, buf.data(), need, &need) &&
        ::ConvertSidToStringSidW(((TOKEN_USER*)buf.data())->User.Sid, &text))
    {
        out = text;
        ::LocalFree(text);
    }
    ::CloseHandle(tok);
    return out;
}

// What a $I file says: when, and from where. Version 1 (Vista to 8.1: a
// fixed 260-character path) and 2 (10 on: the path's length, then it).
bool read_info(const std::wstring& ipath, int64_t& deleted, std::wstring& from)
{
    std::vector<uint8_t> b;
    std::string          err;
    if (!read_all(narrow(ipath), b, err) || b.size() < 24)
        return false;
    uint64_t ver = 0;
    std::memcpy(&ver, b.data(), 8);
    std::memcpy(&deleted, b.data() + 16, 8);
    size_t at = 24, chars = 260;
    if (ver == 2)
    {
        if (b.size() < 28)
            return false;
        uint32_t n = 0;
        std::memcpy(&n, b.data() + 24, 4);
        at    = 28;
        chars = n;
    }
    else if (ver != 1)
        return false;
    if (at + chars * 2 > b.size())
        chars = (b.size() - at) / 2;
    from.assign((const wchar_t*)(b.data() + at), chars);
    from.resize(std::wcslen(from.c_str()));
    return !from.empty();
}

} // namespace

bool find_in_recycle_bin(const std::string& path, int64_t after, std::string& rfile, std::string& ifile)
{
    const std::wstring wpath         = widen(path);
    wchar_t            vol[MAX_PATH] = {};
    const std::wstring sid           = user_sid();
    if (sid.empty() || !::GetVolumePathNameW(wpath.c_str(), vol, MAX_PATH))
        return false;
    const std::wstring bin = std::wstring(vol) + L"$Recycle.Bin\\" + sid + L"\\";
    WIN32_FIND_DATAW   fd;
    HANDLE h = ::FindFirstFileExW((bin + L"$I*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    int64_t best = -1;
    do
    {
        int64_t            when = 0;
        std::wstring       from;
        const std::wstring ip = bin + fd.cFileName;
        if (!read_info(ip, when, from) || when < after || when <= best || _wcsicmp(from.c_str(), wpath.c_str()) != 0)
            continue;
        best  = when;
        ifile = narrow(ip);
        rfile = narrow(bin + L"$R" + (fd.cFileName + 2));
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return best >= 0;
}

bool trash(const std::string& path, std::string& err, Trashed* out)
{
    Meta meta;
    if (out && !get_meta(path, meta, err))
        return false;
    FILETIME started{};
    ::GetSystemTimeAsFileTime(&started);

    ComScope        com;
    IFileOperation* op = nullptr;
    HRESULT hr = ::CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&op));
    if (FAILED(hr))
    {
        err = error_text((DWORD)hr);
        return false;
    }
    IShellItem* item = nullptr;
    RecycleOnly sink;
    DWORD       cookie = 0;
    hr = op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_NOERRORUI | FOF_SILENT |
                               FOFX_RECYCLEONDELETE | FOFX_EARLYFAILURE);
    if (SUCCEEDED(hr))
        hr = ::SHCreateItemFromParsingName(widen(path).c_str(), nullptr, IID_PPV_ARGS(&item));
    if (SUCCEEDED(hr))
        hr = op->Advise(&sink, &cookie);
    if (SUCCEEDED(hr))
        hr = op->DeleteItem(item, nullptr);
    if (SUCCEEDED(hr))
        hr = op->PerformOperations();
    BOOL aborted = FALSE;
    if (SUCCEEDED(hr))
        op->GetAnyOperationsAborted(&aborted);
    if (cookie)
        op->Unadvise(cookie);
    if (item)
        item->Release();
    op->Release();
    if (sink.refused)
    {
        err = "this drive has no Recycle Bin; the file was left as it is";
        return false;
    }
    if (FAILED(hr) || aborted)
    {
        err = FAILED(hr) ? error_text((DWORD)hr) : "the delete was stopped";
        return false;
    }
    if (out)
    {
        // Where it went: $R holds the file, $I what the bin shows of it. The
        // shell names the item it made; failing that, the bin is searched.
        Trashed             t;
        t.meta                = meta;
        const std::wstring& r = sink.in_bin;
        const size_t        cut = r.find_last_of(L'\\');
        if (cut != std::wstring::npos && r.compare(cut + 1, 2, L"$R") == 0)
        {
            t.file = narrow(r);
            t.info = narrow(r.substr(0, cut + 1) + L"$I" + r.substr(cut + 3));
        }
        else
            find_in_recycle_bin(path, ft64(started) - 20000000 /* 2 s of clock slack */, t.file, t.info);
        *out = std::move(t);
    }
    return true;
}

bool untrash(const std::string& path, const Trashed& from, std::string& err)
{
    if (from.file.empty())
    {
        err = "where it went in the Recycle Bin is not known";
        return false;
    }
    const std::wstring wfile = widen(from.file);
    if (::GetFileAttributesW(api_path(wfile).c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        err = "it is no longer in the Recycle Bin";
        return false;
    }
    const std::wstring wpath = widen(path);
    ComScope           com;   // the shell calls below
    // Its folder may have gone with something else deleted since.
    const size_t cut = wpath.find_last_of(L'\\');
    if (cut != std::wstring::npos)
        ::SHCreateDirectoryExW(nullptr, wpath.substr(0, cut).c_str(), nullptr);
    // Back by name on the same drive: the bytes do not move. Whatever has the
    // name now is replaced.
    const std::wstring dest = api_path(wpath);
    const DWORD        now  = ::GetFileAttributesW(dest.c_str());
    if (now != INVALID_FILE_ATTRIBUTES && (now & FILE_ATTRIBUTE_READONLY))
        ::SetFileAttributesW(dest.c_str(), now & kSettable & ~FILE_ATTRIBUTE_READONLY);
    if (!::MoveFileExW(api_path(wfile).c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING))
    {
        err = error_text(::GetLastError());
        return false;
    }
    if (!from.info.empty())
        ::DeleteFileW(api_path(widen(from.info)).c_str());
    // The times and attributes as they were before the delete.
    HANDLE h = ::CreateFileW(dest.c_str(), FILE_WRITE_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE)
    {
        const FILETIME c = ft(from.meta.created), a = ft(from.meta.accessed), w = ft(from.meta.written);
        ::SetFileTime(h, &c, &a, &w);
        ::CloseHandle(h);
    }
    ::SetFileAttributesW(dest.c_str(), from.meta.attrs ? from.meta.attrs : FILE_ATTRIBUTE_NORMAL);
    // Explorer windows on the bin and on the folder see the change.
    ::SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, wfile.c_str(), nullptr);
    ::SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW | SHCNF_FLUSHNOWAIT, wpath.c_str(), nullptr);
    return true;
}

} // namespace files
} // namespace dil
