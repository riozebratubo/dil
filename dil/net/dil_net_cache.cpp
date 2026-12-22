// The HTTP cache: DIL's own, on disk, a private cache in RFC 9111's sense.
//
// One file per URL in the cache directory, named by a 64-bit hash of the URL:
//
//     DHC1
//     url https://api.example.com/items?page=2
//     status 200 OK
//     time 1759262400123                       when the answer arrived (ms)
//     vary Accept-Language: en                 the request headers Vary named
//     header Content-Type: application/json    the answer's headers, in order
//     header ETag: "abc"
//     <blank line>
//     <the body, as the app saw it>
//
// Written to a temporary name and renamed over the old one, so a reader never
// sees half an entry and a crash leaves at worst a stray temporary. What the
// directory holds is kept in memory -- name, size, last use -- so the cache can
// stay under Options::max_bytes by deleting the least recently used; the last
// use is also written as the file's modification time, so the order survives
// the app being restarted.
//
// The rules (freshness, validators, Vary, what may be stored) are the ones
// dil_net.h spells out beside cache::Options. Everything here runs on the pool
// worker performing the request, apart from enable(), clear() and the other
// calls an app makes, so what is shared is under one mutex; files are read and
// written outside it.
//
// Its own translation unit, installed by cache::enable(): an app that never
// calls it links none of this.

#include "dil/net/dil_net.h"
#include "dil/platform/dil_platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <direct.h>
#include <sys/utime.h>
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#include <utime.h>
#endif

namespace dil {
namespace net {
namespace cache {

namespace {

//-----------------------------------------------------------------------------
// Files
//-----------------------------------------------------------------------------

const char* const kExt = ".dhc";

// Paths are UTF-8 everywhere; on Windows the ANSI calls would read them in the
// code page, and a user name outside it would leave the cache off.
#ifdef _WIN32
std::wstring wide(const std::string& s)
{
    const int    n = ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 0, L'\0');
    if (n > 0)
        ::MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
std::string narrow(const wchar_t* w)
{
    const int   n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 1 ? (size_t)(n - 1) : 0, '\0');
    if (n > 1)
        ::WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}
FILE* open_file(const std::string& p, const wchar_t* mode) { return ::_wfopen(wide(p).c_str(), mode); }
void  remove_file(const std::string& p) { ::DeleteFileW(wide(p).c_str()); }
void  make_dir(const std::string& p) { ::_wmkdir(wide(p).c_str()); }
bool  stat_file(const std::string& p, int64_t& size, int64_t& mtime)
{
    struct _stat64 st;
    if (::_wstat64(wide(p).c_str(), &st) != 0)
        return false;
    size  = (int64_t)st.st_size;
    mtime = (int64_t)st.st_mtime;
    return true;
}
#define DHC_RB L"rb"
#define DHC_WB L"wb"
#else
FILE* open_file(const std::string& p, const char* mode) { return fopen(p.c_str(), mode); }
void  remove_file(const std::string& p) { ::remove(p.c_str()); }
void  make_dir(const std::string& p) { mkdir(p.c_str(), 0775); }
bool  stat_file(const std::string& p, int64_t& size, int64_t& mtime)
{
    struct stat st;
    if (stat(p.c_str(), &st) != 0)
        return false;
    size  = (int64_t)st.st_size;
    mtime = (int64_t)st.st_mtime;
    return true;
}
#define DHC_RB "rb"
#define DHC_WB "wb"
#endif

bool make_dirs(const std::string& path)
{
    for (size_t i = 1; i <= path.size(); ++i)
    {
        if (i != path.size() && path[i] != '/' && path[i] != '\\')
            continue;
        const std::string part = path.substr(0, i);
        if (part.empty() || part.back() == ':')
            continue;
        make_dir(part);
    }
    int64_t size, mtime;
    return stat_file(path, size, mtime);
}

bool read_file(const std::string& path, std::string& out)
{
    FILE* f = open_file(path, DHC_RB);
    if (!f)
        return false;
    out.clear();
    char   buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        out.append(buf, n);
    fclose(f);
    return true;
}

// Over whatever was there, all at once, or not at all.
bool write_file(const std::string& path, const std::string& data)
{
    static std::atomic<unsigned> serial{ 0 };
    // The process id in the number as well: two processes sharing the directory would otherwise both
    // write "<path>.tmp0" at once, and one rename could publish the other's half-written bytes. Digits
    // only, which is what our_leftover() in list_dir() recognises.
#ifdef _WIN32
    const unsigned long long pid = (unsigned long long)::GetCurrentProcessId();
#else
    const unsigned long long pid = (unsigned long long)::getpid();
#endif
    const std::string tmp = path + ".tmp" + std::to_string((pid << 32) | serial.fetch_add(1));
    FILE*             f   = open_file(tmp, DHC_WB);
    if (!f)
        return false;
    const bool wrote = fwrite(data.data(), 1, data.size(), f) == data.size();
    const bool shut  = fclose(f) == 0;
    if (!wrote || !shut)
    {
        remove_file(tmp);
        return false;
    }
#ifdef _WIN32
    if (!MoveFileExW(wide(tmp).c_str(), wide(path).c_str(), MOVEFILE_REPLACE_EXISTING))
#else
    if (rename(tmp.c_str(), path.c_str()) != 0)
#endif
    {
        remove_file(tmp);
        return false;
    }
    return true;
}

void touch(const std::string& path, int64_t unix_s)
{
#ifdef _WIN32
    struct _utimbuf t;
    t.actime  = (time_t)unix_s;
    t.modtime = (time_t)unix_s;
    _wutime(wide(path).c_str(), &t);
#else
    struct utimbuf t;
    t.actime  = (time_t)unix_s;
    t.modtime = (time_t)unix_s;
    utime(path.c_str(), &t);
#endif
}

struct Listed
{
    std::string name;
    int64_t     size  = 0;
    int64_t     mtime = 0;
};

// The entries in the directory, and any temporaries a crash left behind
// (which go).
std::vector<Listed> list_dir(const std::string& dir)
{
    std::vector<Listed> out;
    std::vector<std::string> names;
#ifdef _WIN32
    WIN32_FIND_DATAW fd;
    HANDLE           h = FindFirstFileW(wide(dir + "\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE)
    {
        do
        {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                names.push_back(narrow(fd.cFileName));
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
#else
    if (DIR* d = opendir(dir.c_str()))
    {
        while (dirent* e = readdir(d))
            if (e->d_name[0] != '.')
                names.push_back(e->d_name);
        closedir(d);
    }
#endif
    // A write the process did not live to finish leaves "<16 hex>.dhc.tmp<n>"
    // (write_file()): that, and only that, is ours to clear away. Any name
    // with ".tmp" in it went, and Options::dir can be a directory the app
    // keeps other files in -- "notes.tmpl" among them (review 2026-11-05d).
    auto our_leftover = [](const std::string& n) {
        if (n.size() <= 16 + 8 || n.compare(16, 8, ".dhc.tmp") != 0)
            return false;
        for (size_t i = 0; i < n.size(); ++i)
        {
            const char c = n[i];
            const bool ok = i < 16 ? ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))
                                   : (i < 24 || (c >= '0' && c <= '9'));
            if (!ok)
                return false;
        }
        return true;
    };
    for (const std::string& n : names)
    {
        const std::string full = dir + "/" + n;
        if (our_leftover(n))
        {
            // Only one that has sat for a while: a younger one may be another
            // process's (or thread's) write in flight, and removing it would
            // make that write's rename fail.
            int64_t sz = 0, mt = 0;
            if (!stat_file(full, sz, mt) || (int64_t)time(nullptr) - mt >= 60)
                remove_file(full);
            continue;
        }
        if (n.size() <= 4 || n.compare(n.size() - 4, 4, kExt) != 0)
            continue;
        Listed l;
        if (!stat_file(full, l.size, l.mtime))
            continue;
        l.name = n;
        out.push_back(l);
    }
    return out;
}

//-----------------------------------------------------------------------------
// Odds and ends
//-----------------------------------------------------------------------------

int64_t now_ms()
{
    return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

std::string lowered(std::string s)
{
    for (char& c : s)
        c = lower(c);
    return s;
}

std::string trimmed(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t'))
        ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t'))
        --b;
    return s.substr(a, b - a);
}

// The URL a cache entry is for: the request's, without its fragment, which
// never reaches a server.
std::string key_for(const std::string& url)
{
    const size_t hash = url.find('#');
    return hash == std::string::npos ? url : url.substr(0, hash);
}

std::string file_for(const std::string& key)
{
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    for (unsigned char c : key)
    {
        h ^= c;
        h *= 1099511628211ull;
    }
    char name[32];
    snprintf(name, sizeof name, "%016llx%s", (unsigned long long)h, kExt);
    return name;
}

// "Wed, 21 Oct 2015 07:28:00 GMT" and its two older spellings, as unix
// seconds; -1 for anything unreadable. (The cookie jar has its own copy: the
// two are separate translation units that an app may link either of.)
int64_t parse_http_date(const std::string& text)
{
    static const char* const kMonths[12] = { "jan", "feb", "mar", "apr", "may", "jun",
                                             "jul", "aug", "sep", "oct", "nov", "dec" };
    int  day = 0, month = -1, year = 0, hour = 0, minute = 0, second = 0;
    bool have_day = false, have_time = false;

    std::string token;
    auto        take = [&](const std::string& t) {
        if (t.empty())
            return;
        if (t.find(':') != std::string::npos)
        {
            if (sscanf(t.c_str(), "%d:%d:%d", &hour, &minute, &second) >= 2)
                have_time = true;
            return;
        }
        bool digits = true;
        for (char c : t)
            if (c < '0' || c > '9')
                digits = false;
        if (digits)
        {
            const int v = atoi(t.c_str());
            // After the day, a number is the year, "15" in "21-Oct-15" too.
            if (t.size() >= 3 || v > 31 || have_day)
                year = v < 100 ? v + (v < 70 ? 2000 : 1900) : v;
            else
            {
                day      = v;
                have_day = true;
            }
            return;
        }
        const std::string l = lowered(t).substr(0, 3);
        for (int i = 0; i < 12; ++i)
            if (l == kMonths[i])
                month = i;
    };
    for (size_t i = 0; i <= text.size(); ++i)
    {
        const char c = i < text.size() ? text[i] : ' ';
        if (c == ' ' || c == ',' || c == '-' || c == '\t')
        {
            take(token);
            token.clear();
        }
        else
            token += c;
    }
    if (!have_day || month < 0 || year < 1970 || !have_time)
        return -1;

    int       y = year;
    const int m = month + 1;
    y -= m <= 2 ? 1 : 0;
    const int      era  = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe  = (unsigned)(y - era * 400);
    const unsigned doy  = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1);
    const unsigned doe  = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t  days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    return days * 86400 + hour * 3600 + minute * 60 + second;
}

// Cache-Control, as directive -> value ("" for one with no value). Names are
// lower case; a quoted value loses its quotes.
std::map<std::string, std::string> directives(const Headers& h, const char* name)
{
    std::map<std::string, std::string> out;
    for (const std::string& line : h.all(name))
    {
        size_t at = 0;
        while (at <= line.size())
        {
            // A comma inside quotes is not a separator.
            size_t end = at;
            bool   q   = false;
            while (end < line.size() && (q || line[end] != ','))
            {
                if (line[end] == '"')
                    q = !q;
                ++end;
            }
            const std::string part = trimmed(line.substr(at, end - at));
            if (!part.empty())
            {
                const size_t eq = part.find('=');
                std::string  k  = lowered(trimmed(eq == std::string::npos ? part : part.substr(0, eq)));
                std::string  v  = eq == std::string::npos ? std::string() : trimmed(part.substr(eq + 1));
                if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
                    v = v.substr(1, v.size() - 2);
                out[k] = v;
            }
            at = end + 1;
        }
    }
    return out;
}

bool seconds_of(const std::map<std::string, std::string>& d, const char* name, int64_t& out)
{
    auto it = d.find(name);
    if (it == d.end() || it->second.empty())
        return false;
    int64_t v = 0;
    for (char c : it->second)
    {
        if (c < '0' || c > '9')
            return false;
        v = v * 10 + (c - '0');
        if (v > 0x7fffffff)
            v = 0x7fffffff;
    }
    out = v;
    return true;
}

// RFC 9110 15.1: the statuses a cache may store with no explicit freshness,
// given a validator or a heuristic.
bool heuristically_cacheable(int status)
{
    switch (status)
    {
    case 200: case 203: case 204: case 206: case 300: case 301: case 308:
    case 404: case 405: case 410: case 414: case 501:
        return true;
    default:
        return false;
    }
}

// What is not the answer's to keep: the connection's own headers, and a
// Set-Cookie, which is never replayed. Content-Encoding and Content-Length go
// too -- the body kept is the one the app saw, already decompressed -- and a
// Content-Length for it is put back. Age stays: how old a CDN's copy already
// was counts against its max-age (age_of()), and an answer served from here
// gets an Age of its own.
bool kept_header(const std::string& name)
{
    static const char* const kDrop[] = { "connection", "keep-alive", "proxy-connection",
                                         "transfer-encoding", "te", "trailer", "upgrade",
                                         "set-cookie", "set-cookie2", "content-encoding",
                                         "content-length" };
    const std::string l = lowered(name);
    for (const char* d : kDrop)
        if (l == d)
            return false;
    return true;
}

//-----------------------------------------------------------------------------
// An entry
//-----------------------------------------------------------------------------

struct Entry
{
    std::string                                      url;
    int64_t                                          time_ms = 0;
    std::vector<std::pair<std::string, std::string>> vary;
    Response                                         response;
};

std::string encode(const Entry& e)
{
    std::string out = "DHC1\nurl " + e.url + "\nstatus " + std::to_string(e.response.status) + " " +
                      e.response.status_text + "\ntime " + std::to_string(e.time_ms) + "\n";
    for (const auto& v : e.vary)
        out += "vary " + v.first + ": " + v.second + "\n";
    for (const Headers::Entry& h : e.response.headers)
        out += "header " + h.name + ": " + h.value + "\n";
    out += "\n";
    out += e.response.body;
    return out;
}

bool decode(const std::string& text, Entry& e)
{
    const size_t end = text.find("\n\n");
    if (end == std::string::npos || text.compare(0, 5, "DHC1\n") != 0)
        return false;
    size_t at = 5;
    while (at < end)
    {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos || nl > end)
            nl = end;
        const std::string line = text.substr(at, nl - at);
        at                     = nl + 1;
        const size_t sp        = line.find(' ');
        if (sp == std::string::npos)
            continue;
        const std::string what = line.substr(0, sp);
        const std::string rest = line.substr(sp + 1);
        if (what == "url")
            e.url = rest;
        else if (what == "status")
        {
            e.response.status      = atoi(rest.c_str());
            const size_t sp2       = rest.find(' ');
            e.response.status_text = sp2 == std::string::npos ? std::string() : rest.substr(sp2 + 1);
        }
        else if (what == "time")
            e.time_ms = (int64_t)atoll(rest.c_str());
        else if (what == "vary" || what == "header")
        {
            const size_t colon = rest.find(':');
            if (colon == std::string::npos)
                continue;
            const std::string n = rest.substr(0, colon);
            const std::string v = trimmed(rest.substr(colon + 1));
            if (what == "vary")
                e.vary.emplace_back(n, v);
            else
                e.response.headers.add(n, v);
        }
    }
    e.response.body = text.substr(end + 2);
    return e.response.status > 0 && !e.url.empty();
}

//-----------------------------------------------------------------------------
// The cache
//-----------------------------------------------------------------------------

struct Slot
{
    int64_t size      = 0;
    int64_t last_used = 0;   // unix seconds
};

struct State
{
    std::mutex                  m;
    bool                        on        = false;
    std::string                 dir;
    int64_t                     max_bytes = 50ll << 20;
    int64_t                     max_entry = 8ll << 20;
    std::map<std::string, Slot> slots;   // file name -> size, last use
    int64_t                     total = 0;
};

// Namespace scope, not a function-local static: the build has
// -fno-threadsafe-statics and the hooks run on pool workers.
State g_state;

std::string path_of(const std::string& name)
{
    std::lock_guard<std::mutex> lock(g_state.m);
    return g_state.dir + "/" + name;
}

// The caller holds the lock. Oldest first, until the cache fits: a heap of
// the entries by last use, O(n + k log n) for k removed, where a scan of
// every entry for each one removed was O(k n) (review 2026-11-08). Of two
// used in the same second, the one first by name goes first, as before.
void evict_locked()
{
    if (g_state.total <= g_state.max_bytes || g_state.slots.empty())
        return;
    using It = std::map<std::string, Slot>::iterator;
    std::vector<It> heap;
    heap.reserve(g_state.slots.size());
    for (It it = g_state.slots.begin(); it != g_state.slots.end(); ++it)
        heap.push_back(it);
    const auto later = [](const It& a, const It& b) {
        if (a->second.last_used != b->second.last_used)
            return a->second.last_used > b->second.last_used;
        return a->first > b->first;
    };
    std::make_heap(heap.begin(), heap.end(), later);
    while (g_state.total > g_state.max_bytes && !heap.empty())
    {
        std::pop_heap(heap.begin(), heap.end(), later);
        const It oldest = heap.back();
        heap.pop_back();
        remove_file(g_state.dir + "/" + oldest->first);
        g_state.total -= oldest->second.size;
        g_state.slots.erase(oldest);
    }
}

void note_written(const std::string& name, int64_t size)
{
    std::lock_guard<std::mutex> lock(g_state.m);
    auto it = g_state.slots.find(name);
    if (it != g_state.slots.end())
        g_state.total -= it->second.size;
    Slot& s      = g_state.slots[name];
    s.size       = size;
    s.last_used  = (int64_t)time(nullptr);
    g_state.total += size;
    evict_locked();
}

void note_used(const std::string& name)
{
    const int64_t now = (int64_t)time(nullptr);
    std::string   path;
    {
        std::lock_guard<std::mutex> lock(g_state.m);
        auto it = g_state.slots.find(name);
        if (it == g_state.slots.end())
            return;
        it->second.last_used = now;
        path                 = g_state.dir + "/" + name;
    }
    touch(path, now);
}

void forget(const std::string& name)
{
    std::lock_guard<std::mutex> lock(g_state.m);
    auto it = g_state.slots.find(name);
    if (it == g_state.slots.end())
        return;
    remove_file(g_state.dir + "/" + name);
    g_state.total -= it->second.size;
    g_state.slots.erase(it);
}

bool is_on()
{
    std::lock_guard<std::mutex> lock(g_state.m);
    return g_state.on;
}

bool load(const std::string& key, Entry& e)
{
    std::string text;
    if (!read_file(path_of(file_for(key)), text))
        return false;
    return decode(text, e) && e.url == key;   // a hash collision is a miss
}

bool save(const std::string& key, const Entry& e)
{
    const std::string name = file_for(key);
    const std::string text = encode(e);
    if (!write_file(path_of(name), text))
        return false;
    note_written(name, (int64_t)text.size());
    return true;
}

//-- freshness ----------------------------------------------------------------

// How long the answer is fresh for, from when it was generated, in seconds;
// -1 when HTTP gives no answer at all (it is then only as good as a
// revalidation). An answer with no Date was generated when it arrived,
// `received` (unix seconds), as RFC 9110 6.6.1 has a recipient take it.
int64_t lifetime_of(const Response& r, int64_t received)
{
    const auto d = directives(r.headers, "Cache-Control");
    int64_t    s = 0;
    if (seconds_of(d, "max-age", s))
        return s;
    int64_t       date    = parse_http_date(r.headers.value("Date"));
    const int64_t expires = parse_http_date(r.headers.value("Expires"));
    if (date < 0 && !r.headers.has("Date"))
        date = received;
    if (r.headers.has("Expires"))
    {
        // An Expires that does not parse -- "0" is common -- means already.
        if (expires < 0)
            return 0;
        return date >= 0 ? expires - date : 0;
    }
    if (heuristically_cacheable(r.status) && r.headers.has("Last-Modified"))
    {
        const int64_t modified = parse_http_date(r.headers.value("Last-Modified"));
        if (date >= 0 && modified >= 0 && date > modified)
        {
            const int64_t h = (date - modified) / 10;
            return h > 86400 ? 86400 : h;
        }
    }
    return -1;
}

// RFC 9111 4.2.3, with the one clock this cache has: when the answer arrived.
int64_t age_of(const Entry& e)
{
    const int64_t now      = now_ms() / 1000;
    const int64_t received = e.time_ms / 1000;
    const int64_t date     = parse_http_date(e.response.headers.value("Date"));
    int64_t       apparent = date >= 0 ? received - date : 0;
    if (apparent < 0)
        apparent = 0;
    // Held as seconds_of() holds a max-age: an Age past int64 was undefined to
    // atoll, and one near it overflowed `initial + resident` below into a
    // negative age -- a stale entry served as fresh (review 2026-11-05f).
    int64_t   age_value = 0;
    const auto a = e.response.headers.find("Age");
    if (a)
        for (char c : trimmed(*a))
        {
            if (c < '0' || c > '9')
                break;
            age_value = age_value * 10 + (c - '0');
            if (age_value > 0x7fffffff)
            {
                age_value = 0x7fffffff;
                break;
            }
        }
    const int64_t initial = apparent > age_value ? apparent : age_value;
    const int64_t resident = now - received;
    return initial + (resident > 0 ? resident : 0);
}

bool vary_matches(const Entry& e, const Request& hop)
{
    for (const auto& v : e.vary)
        if (trimmed(hop.headers.value(v.first)) != v.second)
            return false;
    return true;
}

//-----------------------------------------------------------------------------
// The four moments the core calls
//-----------------------------------------------------------------------------

detail::CacheVerdict lookup(const Request& hop, Response& stored, Headers& conditional)
{
    if (!is_on())
        return detail::CacheVerdict::Miss;
    const CacheMode mode = hop.cache_mode;
    if (mode == CacheMode::NetworkOnly || mode == CacheMode::NoStore)
        return detail::CacheVerdict::Miss;

    // What the request itself says. Its own conditional headers mean the app
    // is revalidating by hand, and the answer is its to read.
    const auto req = directives(hop.headers, "Cache-Control");
    if (req.count("no-store") || hop.headers.has("If-None-Match") ||
        hop.headers.has("If-Modified-Since") || hop.headers.has("Range"))
        return mode == CacheMode::CacheOnly ? detail::CacheVerdict::Unavailable : detail::CacheVerdict::Miss;
    int64_t   req_max_age = -1;
    const bool req_no_cache = req.count("no-cache") ||
                              lowered(hop.headers.value("Pragma")).find("no-cache") != std::string::npos ||
                              (seconds_of(req, "max-age", req_max_age) && req_max_age == 0);

    const std::string key = key_for(hop.url);
    Entry             e;
    if (!load(key, e) || !vary_matches(e, hop))
        return mode == CacheMode::CacheOnly ? detail::CacheVerdict::Unavailable : detail::CacheVerdict::Miss;

    const std::string name = file_for(key);
    const int64_t     age  = age_of(e);

    if (mode == CacheMode::PreferCache || mode == CacheMode::CacheOnly)
    {
        stored = std::move(e.response);
        stored.headers.set("Age", std::to_string(age));
        note_used(name);
        return detail::CacheVerdict::Fresh;
    }

    const auto    resp     = directives(e.response.headers, "Cache-Control");
    const int64_t lifetime = lifetime_of(e.response, e.time_ms / 1000);
    if (!req_no_cache && !resp.count("no-cache") && lifetime > age &&
        (req_max_age < 0 || age <= req_max_age))
    {
        stored = std::move(e.response);
        stored.headers.set("Age", std::to_string(age));
        note_used(name);
        return detail::CacheVerdict::Fresh;
    }

    // Stale, or the request or the answer insists on asking: ask, if there is
    // anything to ask with.
    const std::string etag     = e.response.headers.value("ETag");
    const std::string modified = e.response.headers.value("Last-Modified");
    if (etag.empty() && modified.empty())
        return detail::CacheVerdict::Miss;
    if (!etag.empty())
        conditional.set("If-None-Match", etag);
    if (!modified.empty())
        conditional.set("If-Modified-Since", modified);
    stored = std::move(e.response);
    return detail::CacheVerdict::Revalidate;
}

void refresh(const Request& hop, const Response& not_modified, Response& stored)
{
    if (!is_on())
        return;
    const std::string key = key_for(hop.url);
    Entry             e;
    if (!load(key, e))
        return;
    // RFC 9111 4.3.4: the 304's headers replace the stored ones of the same
    // name; the body stays. The old Age goes whether or not the 304 has one: it
    // said how old the copy was when it arrived, and left in, an answer whose
    // Age had reached its max-age went back to the server on every use.
    e.response.headers.remove("Age");
    for (const Headers::Entry& h : not_modified.headers)
        if (kept_header(h.name))
            e.response.headers.set(h.name, h.value);
    e.time_ms = now_ms();
    save(key, e);
    stored = e.response;
    stored.headers.set("Age", "0");
}

void store(const Request& hop, const Response& answer, const std::string& body, bool complete)
{
    if (!is_on() || !complete || hop.cache_mode == CacheMode::NoStore)
        return;
    const std::string key = key_for(hop.url);

    const auto req  = directives(hop.headers, "Cache-Control");
    const auto resp = directives(answer.headers, "Cache-Control");
    if (req.count("no-store") || hop.headers.has("Range"))
        return;
    if (resp.count("no-store") || lowered(answer.headers.value("Vary")).find('*') != std::string::npos ||
        !heuristically_cacheable(answer.status) || answer.status == 206)
    {
        // An answer that must not be kept also means the old one is no good.
        if (resp.count("no-store"))
            forget(file_for(key));
        return;
    }

    // Worth keeping only if it can be used again: fresh for a while, or with
    // something to revalidate it by.
    const bool validators = answer.headers.has("ETag") || answer.headers.has("Last-Modified");
    const int64_t lifetime = lifetime_of(answer, now_ms() / 1000);
    if (lifetime <= 0 && !validators)
        return;

    int64_t max_entry;
    {
        std::lock_guard<std::mutex> lock(g_state.m);
        max_entry = g_state.max_entry;
    }
    if ((int64_t)body.size() > max_entry)
        return;

    Entry e;
    e.url                  = key;
    e.time_ms              = now_ms();
    e.response.status      = answer.status;
    e.response.status_text = answer.status_text;
    for (const Headers::Entry& h : answer.headers)
        if (kept_header(h.name))
            e.response.headers.add(h.name, h.value);
    e.response.headers.set("Content-Length", std::to_string(body.size()));
    e.response.body = body;

    // The request headers Vary names, as this request sent them.
    for (const std::string& line : answer.headers.all("Vary"))
    {
        size_t at = 0;
        while (at <= line.size())
        {
            size_t comma = line.find(',', at);
            if (comma == std::string::npos)
                comma = line.size();
            const std::string n = trimmed(line.substr(at, comma - at));
            if (!n.empty())
                e.vary.emplace_back(n, trimmed(hop.headers.value(n)));
            at = comma + 1;
        }
    }
    save(key, e);
}

void invalidate(const Request& hop, const Response& answer)
{
    if (!is_on())
        return;
    forget(file_for(key_for(hop.url)));

    // RFC 9111 4.4: Location and Content-Location too, when they are the same
    // origin as the request.
    Url base;
    if (!Url::parse(hop.url, base))
        return;
    for (const char* h : { "Location", "Content-Location" })
    {
        const std::string* v = answer.headers.find(h);
        Url                target;
        if (v && Url::resolve(base, *v, target) && target.origin() == base.origin())
            forget(file_for(key_for(target.str())));
    }
}

detail::CacheHooks g_hooks = { &lookup, &refresh, &store, &invalidate, 8u << 20 };

// A directory that cannot be used turns the cache off: carrying on in the one
// an earlier enable() named would write where the app no longer wants it
// (review 2026-11-04d).
void turn_off()
{
    std::lock_guard<std::mutex> lock(g_state.m);
    g_state.on = false;
    g_state.dir.clear();
    g_state.slots.clear();
    g_state.total = 0;
}

} // namespace

//-----------------------------------------------------------------------------
// The app's side
//-----------------------------------------------------------------------------

void enable(const Options& options)
{
    std::string dir = options.dir;
    if (dir.empty())
    {
        dir = ::dil::platform::cache_dir();
        if (dir.empty())
        {
            turn_off();   // nowhere to put it: there is no cache
            return;
        }
        dir += "/dil-http";
    }
    while (dir.size() > 1 && (dir.back() == '/' || dir.back() == '\\'))
        dir.pop_back();
    if (!make_dirs(dir))
    {
        turn_off();
        return;
    }

    const std::vector<Listed> found = list_dir(dir);
    {
        std::lock_guard<std::mutex> lock(g_state.m);
        g_state.dir       = dir;
        g_state.max_bytes = options.max_bytes > 0 ? options.max_bytes : (50ll << 20);
        g_state.max_entry = options.max_entry > 0 ? options.max_entry : (8ll << 20);
        if (g_state.max_entry > g_state.max_bytes)
            g_state.max_entry = g_state.max_bytes;
        g_state.slots.clear();
        g_state.total = 0;
        for (const Listed& l : found)
        {
            Slot s;
            s.size      = l.size;
            s.last_used = l.mtime;
            g_state.slots[l.name] = s;
            g_state.total += l.size;
        }
        evict_locked();
        g_state.on       = true;
        g_hooks.max_entry = (size_t)g_state.max_entry;
    }
    detail::set_cache_hooks(&g_hooks);
}

bool enabled() { return is_on(); }

void clear()
{
    std::lock_guard<std::mutex> lock(g_state.m);
    if (g_state.dir.empty())
        return;
    for (const Listed& l : list_dir(g_state.dir))
        remove_file(g_state.dir + "/" + l.name);
    g_state.slots.clear();
    g_state.total = 0;
}

int64_t size()
{
    std::lock_guard<std::mutex> lock(g_state.m);
    return g_state.total;
}

size_t count()
{
    std::lock_guard<std::mutex> lock(g_state.m);
    return g_state.slots.size();
}

bool remove(const std::string& url)
{
    const std::string name = file_for(key_for(url));
    {
        std::lock_guard<std::mutex> lock(g_state.m);
        if (!g_state.slots.count(name))
            return false;
    }
    forget(name);
    return true;
}

std::string directory()
{
    std::lock_guard<std::mutex> lock(g_state.m);
    return g_state.dir;
}

} // namespace cache
} // namespace net
} // namespace dil
