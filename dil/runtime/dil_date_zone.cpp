// Named time zones for `date`: "Europe/Paris" read from the system's own tz data.
// See dil_date.h ("Time zones").
//
// Android, Linux and macOS keep the IANA database as TZif files (RFC 8536) --
// Android all of them in one tzdata file with an index, bionic's format; the
// others one file a zone under /usr/share/zoneinfo -- which are read here: the
// transitions they list, then the POSIX TZ rule in their footer for the years
// after the last one. Windows has no TZif files, but since Windows 10 1903 ships
// ICU (icu.dll), which knows the same zones; it is loaded when first needed, so
// an older Windows only has no named zones.
//
// Its own translation unit: an app that never names a zone links none of it, and
// a date's zone handle (dil_date_internal.h) is how dil_date.cpp reaches it.
#include "dil/runtime/dil_date.h"
#include "dil/runtime/dil_date_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <set>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

namespace dil {

using namespace date_detail;

namespace {

//-----------------------------------------------------------------------------
// TZif
//-----------------------------------------------------------------------------

int64_t be32(const uint8_t* p) { return (int32_t)((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]); }
int64_t be64(const uint8_t* p) { return (int64_t)((uint64_t)(uint32_t)be32(p) << 32 | (uint32_t)be32(p + 4)); }

// One rule date of a POSIX TZ string: "M3.2.0" (the 2nd Sunday of March), "J60"
// (the 60th day, never counting February 29) or "59" (from 0, counting it), at
// a time of day that may be negative or past 24 hours.
struct RuleDate
{
    char    kind = 'M';   // 'M', 'J' or 'n'
    int     m = 0, w = 0, d = 0, n = 0;
    int64_t secs = 7200;

    // The moment it names in `year`, in seconds on the clock it is read on.
    int64_t at(int year) const
    {
        int64_t day;
        if (kind == 'M')
        {
            const int first = days_from_civil(year, m, 1);
            int       dd    = (d - weekday_of(first) + 7) % 7 + (w - 1) * 7;
            const int len   = date_days_in_month(year, m - 1);
            while (dd >= len)
                dd -= 7;
            day = (int64_t)first + dd;
        }
        else if (kind == 'J')
            day = (int64_t)days_from_civil(year, 1, 1) + n - 1 + (date_is_leap_year(year) && n >= 60 ? 1 : 0);
        else
            day = (int64_t)days_from_civil(year, 1, 1) + n;
        return day * 86400 + secs;
    }
};

// The footer of a TZif file: "CET-1CEST,M3.5.0,M10.5.0/3", "<-03>3".
struct PosixRule
{
    bool        valid   = false;
    bool        has_dst = false;
    int64_t     std_off = 0, dst_off = 0;   // seconds east of UTC
    std::string std_abbr, dst_abbr;
    RuleDate    start, end;

    bool parse(const std::string& s)
    {
        size_t i = 0;
        if (!name(s, i, std_abbr) || !offset(s, i, std_off))
            return false;
        std_off = -std_off;   // POSIX counts west
        valid   = true;
        if (i == s.size())
            return true;
        if (!name(s, i, dst_abbr))
            return valid = false;
        dst_off = std_off + 3600;
        if (i < s.size() && s[i] != ',')
        {
            if (!offset(s, i, dst_off))
                return valid = false;
            dst_off = -dst_off;
        }
        has_dst = true;
        if (i == s.size())
        {
            // No rule: the US one, as tzcode assumes.
            start.kind = end.kind = 'M';
            start.m = 3, start.w = 2, start.d = 0;
            end.m = 11, end.w = 1, end.d = 0;
            return true;
        }
        if (s[i] != ',' || !rule(s, ++i, start) || i >= s.size() || s[i] != ',' || !rule(s, ++i, end) ||
            i != s.size())
            return valid = false;
        return true;
    }

    static bool name(const std::string& s, size_t& i, std::string& out)
    {
        if (i < s.size() && s[i] == '<')
        {
            const size_t e = s.find('>', i);
            if (e == std::string::npos)
                return false;
            out = s.substr(i + 1, e - i - 1);
            i   = e + 1;
            return true;
        }
        const size_t b = i;
        while (i < s.size() && ((s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= 'a' && s[i] <= 'z')))
            ++i;
        out = s.substr(b, i - b);
        return i - b >= 3;
    }

    // [+-]hh[:mm[:ss]], in seconds.
    static bool offset(const std::string& s, size_t& i, int64_t& out)
    {
        int sign = 1;
        if (i < s.size() && (s[i] == '+' || s[i] == '-'))
            sign = s[i++] == '-' ? -1 : 1;
        int64_t parts[3] = { 0, 0, 0 };
        for (int k = 0; k < 3; ++k)
        {
            if (k && (i >= s.size() || s[i] != ':'))
                break;
            if (k)
                ++i;
            const size_t b = i;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9')
                parts[k] = parts[k] * 10 + (s[i++] - '0');
            if (i == b)
                return false;
        }
        out = sign * (parts[0] * 3600 + parts[1] * 60 + parts[2]);
        return true;
    }

    static bool rule(const std::string& s, size_t& i, RuleDate& r)
    {
        auto num = [&](int& v) {
            const size_t b = i;
            v              = 0;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9')
                v = v * 10 + (s[i++] - '0');
            return i > b;
        };
        if (i < s.size() && s[i] == 'M')
        {
            ++i;
            r.kind = 'M';
            if (!num(r.m) || i >= s.size() || s[i++] != '.' || !num(r.w) || i >= s.size() || s[i++] != '.' ||
                !num(r.d) || r.m < 1 || r.m > 12 || r.w < 1 || r.w > 5 || r.d > 6)
                return false;
        }
        else if (i < s.size() && s[i] == 'J')
        {
            ++i;
            r.kind = 'J';
            if (!num(r.n) || r.n < 1 || r.n > 365)
                return false;
        }
        else
        {
            r.kind = 'n';
            if (!num(r.n) || r.n > 365)
                return false;
        }
        r.secs = 7200;
        if (i < s.size() && s[i] == '/')
            return offset(s, ++i, r.secs);
        return true;
    }

    // Seconds east of UTC at the UTC second `t`.
    int64_t at(int64_t t, bool& dst, const std::string*& abbr) const
    {
        dst  = false;
        abbr = &std_abbr;
        if (!has_dst)
            return std_off;
        int y, m, d;
        civil_from_days((int)floor_div(t + std_off, 86400), y, m, d);
        const int64_t s = start.at(y) - std_off;   // the change to daylight time, on the standard clock
        const int64_t e = end.at(y) - dst_off;     // and back, on the daylight one
        dst = s < e ? (t >= s && t < e) : !(t >= e && t < s);
        if (dst)
            abbr = &dst_abbr;
        return dst ? dst_off : std_off;
    }
};

class TzifZone final : public NamedZone
{
public:
    bool parse(const uint8_t* p, size_t n)
    {
        if (n < 44 || memcmp(p, "TZif", 4) != 0)
            return false;
        const uint8_t version = p[4];
        size_t        at      = 0;
        // The version 1 block, with 32-bit times; skipped when a 64-bit one follows.
        auto block = [&](size_t h, int tsize, size_t& end) -> bool {
            if (h + 44 > n)
                return false;
            const int64_t isut = be32(p + h + 20), isstd = be32(p + h + 24), leap = be32(p + h + 28),
                          timecnt = be32(p + h + 32), typecnt = be32(p + h + 36), charcnt = be32(p + h + 40);
            if (isut < 0 || isstd < 0 || leap < 0 || timecnt < 0 || typecnt <= 0 || charcnt < 0 || typecnt > 256)
                return false;
            // Summed in 64 bits and checked before it is a size_t: on a 32-bit
            // build a count near 2^31 wrapped the sum to something that fit.
            const int64_t body = timecnt * tsize + timecnt + typecnt * 6 + charcnt + leap * (tsize + 4) +
                                 isstd + isut;
            if (body > (int64_t)(n - h - 44))
                return false;
            end = h + 44 + (size_t)body;
            if (tsize == 4 && version >= '2')
                return true;   // only its length was needed
            const uint8_t* q = p + h + 44;
            trans_.resize((size_t)timecnt);
            idx_.resize((size_t)timecnt);
            for (int64_t i = 0; i < timecnt; ++i)
                trans_[(size_t)i] = tsize == 8 ? be64(q + i * 8) : be32(q + i * 4);
            q += timecnt * tsize;
            for (int64_t i = 0; i < timecnt; ++i)
            {
                idx_[(size_t)i] = q[i];
                if (q[i] >= typecnt)
                    return false;
            }
            q += timecnt;
            const uint8_t* chars = q + typecnt * 6;
            types_.resize((size_t)typecnt);
            for (int64_t i = 0; i < typecnt; ++i)
            {
                types_[(size_t)i].off = be32(q + i * 6);
                types_[(size_t)i].dst = q[i * 6 + 4] != 0;
                const uint8_t a       = q[i * 6 + 5];
                if (a < charcnt)
                    types_[(size_t)i].abbr = std::string((const char*)chars + a,
                                                         strnlen((const char*)chars + a, (size_t)(charcnt - a)));
            }
            return true;
        };
        size_t end = 0;
        if (!block(0, 4, end))
            return false;
        if (version >= '2')
        {
            at = end;
            if (!block(at, 8, end))
                return false;
            // The footer: "\n" TZ "\n".
            if (end < n && p[end] == '\n')
            {
                const uint8_t* f = p + end + 1;
                const uint8_t* e = (const uint8_t*)memchr(f, '\n', n - end - 1);
                if (e && e > f)
                    footer_.parse(std::string((const char*)f, (size_t)(e - f)));
            }
        }
        return true;
    }

    int64_t offset_at(int64_t utc_ms, bool* dst, std::string* abbr) override
    {
        const int64_t t = floor_div(utc_ms, 1000);
        const Type*   ty;
        if (trans_.empty() || t < trans_.front())
        {
            // Before the first change: the zone's first type, or the rule when
            // the file lists no changes at all (a "slim" one for a fixed zone).
            if (trans_.empty() && footer_.valid)
                return from_footer(t, dst, abbr);
            ty = &types_[0];
        }
        else
        {
            const size_t i = (size_t)(std::upper_bound(trans_.begin(), trans_.end(), t) - trans_.begin()) - 1;
            if (i + 1 == trans_.size() && footer_.valid)
                return from_footer(t, dst, abbr);
            ty = &types_[idx_[i]];
        }
        if (dst)
            *dst = ty->dst;
        if (abbr && is_name(ty->abbr))
            *abbr = ty->abbr;
        return ty->off * 1000;
    }

private:
    struct Type
    {
        int64_t     off = 0;
        bool        dst = false;
        std::string abbr;
    };

    static bool is_name(const std::string& s)
    {
        if (s.empty())
            return false;
        for (char c : s)
            if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')))
                return false;
        return true;
    }

    int64_t from_footer(int64_t t, bool* dst, std::string* abbr) const
    {
        bool               d = false;
        const std::string* a = nullptr;
        const int64_t      o = footer_.at(t, d, a);
        if (dst)
            *dst = d;
        if (abbr && a && is_name(*a))
            *abbr = *a;
        return o * 1000;
    }

    std::vector<int64_t> trans_;
    std::vector<uint8_t> idx_;
    std::vector<Type>    types_;
    PosixRule            footer_;
};

//-----------------------------------------------------------------------------
// Where the TZif data is
//-----------------------------------------------------------------------------

// A UTF-8 path, on Windows too.
FILE* open_read(const std::string& path)
{
#ifdef _WIN32
    const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (n <= 0)
        return nullptr;
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
    FILE* f = nullptr;
    return _wfopen_s(&f, w.c_str(), L"rb") == 0 ? f : nullptr;
#else
    return fopen(path.c_str(), "rb");
#endif
}

bool read_file(const std::string& path, std::vector<uint8_t>& out, long offset = 0, long length = -1)
{
    FILE* f = open_read(path);
    if (!f)
        return false;
    if (length < 0)
    {
        if (fseek(f, 0, SEEK_END) != 0)
        {
            fclose(f);
            return false;
        }
        length = ftell(f) - offset;
    }
    if (length < 0 || length > (64 << 20) || fseek(f, offset, SEEK_SET) != 0)
    {
        fclose(f);
        return false;
    }
    out.resize((size_t)length);
    const bool ok = fread(out.data(), 1, (size_t)length, f) == (size_t)length;
    fclose(f);
    return ok;
}

bool is_dir(const std::string& path)
{
#ifdef _WIN32
    const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (n <= 0)
        return false;
    std::wstring w((size_t)n, L' ');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
    const DWORD a = GetFileAttributesW(w.c_str());   // UTF-8, as open_read() above
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

// Android's tzdata: "tzdata2026c\0", then the index's and the data's offsets, and
// 52 bytes an entry -- the name in 40, the TZif's start (from the data) and length.
struct Bundle
{
    std::string                                        path;
    long                                               data = 0;
    std::vector<std::pair<std::string, std::pair<long, long>>> index;   // sorted by name

    bool open(const std::string& p)
    {
        std::vector<uint8_t> head;
        if (!read_file(p, head, 0, 24) || memcmp(head.data(), "tzdata", 6) != 0)
            return false;
        const int64_t index_at = be32(head.data() + 12), data_at = be32(head.data() + 16);
        if (index_at < 24 || data_at < index_at || (data_at - index_at) % 52 != 0)
            return false;
        std::vector<uint8_t> raw;
        if (!read_file(p, raw, (long)index_at, (long)(data_at - index_at)))
            return false;
        index.clear();
        for (size_t i = 0; i + 52 <= raw.size(); i += 52)
        {
            const char* name = (const char*)raw.data() + i;
            index.push_back({ std::string(name, strnlen(name, 40)),
                              { (long)be32(raw.data() + i + 40), (long)be32(raw.data() + i + 44) } });
        }
        std::sort(index.begin(), index.end());
        path = p;
        data = (long)data_at;
        return true;
    }

    bool read(const std::string& name, std::vector<uint8_t>& out) const
    {
        auto it = std::lower_bound(index.begin(), index.end(), name,
                                   [](const std::pair<std::string, std::pair<long, long>>& e, const std::string& n) {
                                       return e.first < n;
                                   });
        if (it == index.end() || it->first != name)
            return false;
        return read_file(path, out, data + it->second.first, it->second.second);
    }
};

std::mutex                g_mu;
std::string               g_override;    // date_use_tzdata()
bool                      g_resolved = false;
std::unique_ptr<Bundle>   g_bundle;      // Android's file, or the override's
std::string               g_dir;         // or a zoneinfo directory
std::set<std::string>     g_missing;     // names looked for and not found

std::string env(const char* name);   // below

// Where TZif data is read from, decided once (and again after date_use_tzdata).
void resolve_source_locked()
{
    if (g_resolved)
        return;
    g_resolved = true;
    g_bundle.reset();
    g_dir.clear();
    auto try_path = [](const std::string& p) {
        if (p.empty())
            return false;
        if (is_dir(p))
        {
            g_dir = p;
            return true;
        }
        std::unique_ptr<Bundle> b(new Bundle);
        if (b->open(p))
        {
            g_bundle = std::move(b);
            return true;
        }
        return false;
    };
    if (!g_override.empty())
    {
        try_path(g_override);
        return;
    }
#if defined(__ANDROID__)
    for (const char* p : { "/apex/com.android.tzdata/etc/tz/tzdata", "/data/misc/zoneinfo/current/tzdata",
                           "/system/usr/share/zoneinfo/tzdata" })
        if (try_path(p))
            return;
#elif !defined(_WIN32)
    if (try_path(env("TZDIR")))
        return;
    for (const char* p : { "/usr/share/zoneinfo", "/var/db/timezone/zoneinfo", "/usr/lib/zoneinfo",
                           "/usr/share/lib/zoneinfo" })
        if (try_path(p))
            return;
#endif
}

// A name the tz database could have: letters, digits, "/", "_", "-", "+", and no
// way out of the directory.
bool plausible_name(const std::string& n)
{
    if (n.empty() || n.size() > 64 || n[0] == '/' || n.find("..") != std::string::npos)
        return false;
    for (char c : n)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/' ||
              c == '_' || c == '-' || c == '+'))
            return false;
    return true;
}

NamedZone* load_tzif_locked(const std::string& name)
{
    resolve_source_locked();
    std::vector<uint8_t> bytes;
    if (g_bundle)
    {
        if (!g_bundle->read(name, bytes))
            return nullptr;
    }
    else if (!g_dir.empty())
    {
        if (!read_file(g_dir + "/" + name, bytes))
            return nullptr;
    }
    else
        return nullptr;
    std::unique_ptr<TzifZone> z(new TzifZone);
    if (!z->parse(bytes.data(), bytes.size()))
        return nullptr;
    return z.release();
}

// The zones a picker would offer: the IANA database's places and UTC, leaving out
// its legacy names ("US/Eastern", "EST5EDT", "Etc/GMT+3").
bool listed_zone(const std::string& n)
{
    static const char* const kAreas[] = { "Africa/",   "America/", "Antarctica/", "Arctic/",  "Asia/",
                                          "Atlantic/", "Australia/", "Europe/",   "Indian/", "Pacific/" };
    for (const char* a : kAreas)
        if (n.compare(0, strlen(a), a) == 0)
            return true;
    return n == "UTC";
}

#ifndef _WIN32
void walk_dir(const std::string& root, const std::string& rel, std::vector<std::string>& out, int depth)
{
    if (depth > 3)
        return;
    DIR* d = opendir((root + (rel.empty() ? "" : "/" + rel)).c_str());
    if (!d)
        return;
    while (dirent* e = readdir(d))
    {
        const std::string n = e->d_name;
        if (n.empty() || n[0] == '.')
            continue;
        const std::string r = rel.empty() ? n : rel + "/" + n;
        if (is_dir(root + "/" + r))
            walk_dir(root, r, out, depth + 1);
        else if (listed_zone(r))
            out.push_back(r);
    }
    closedir(d);
}
#endif

//-----------------------------------------------------------------------------
// Windows: ICU
//-----------------------------------------------------------------------------

#ifdef _WIN32
typedef uint16_t UChar;
typedef int      UErrorCode;

struct Icu
{
    bool ok = false;
    void* (*open)(const UChar*, int32_t, const char*, int, UErrorCode*)                       = nullptr;
    void (*close)(void*)                                                                      = nullptr;
    void (*set_millis)(void*, double, UErrorCode*)                                            = nullptr;
    int32_t (*get)(const void*, int, UErrorCode*)                                             = nullptr;
    int32_t (*canonical)(const UChar*, int32_t, UChar*, int32_t, int8_t*, UErrorCode*)        = nullptr;
    int32_t (*default_zone)(UChar*, int32_t, UErrorCode*)                                     = nullptr;
    void* (*zone_ids)(int, const char*, const int32_t*, UErrorCode*)                          = nullptr;
    const char* (*next)(void*, int32_t*, UErrorCode*)                                         = nullptr;
    void (*enum_close)(void*)                                                                 = nullptr;
    int32_t (*display_name)(const void*, int, const char*, UChar*, int32_t, UErrorCode*)      = nullptr;

    // Loaded once, under call_once: a function-local static is not made
    // thread-safely in DIL's builds (/Zc:threadSafeInit-), and the local zone's
    // name and a zone's offsets are asked for from any thread.
    static const Icu& get_icu()
    {
        static std::once_flag once;   // constant-initialised: no guard needed
        static Icu            icu;    // trivially made: likewise
        std::call_once(once, [] {
            Icu&    r = icu;
            HMODULE m = LoadLibraryExW(L"icu.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!m)
                return;
            auto f = [&](auto& slot, const char* name) {
                slot = reinterpret_cast<typename std::remove_reference<decltype(slot)>::type>(
                    reinterpret_cast<void*>(GetProcAddress(m, name)));
                return slot != nullptr;
            };
            r.ok = f(r.open, "ucal_open") && f(r.close, "ucal_close") && f(r.set_millis, "ucal_setMillis") &&
                   f(r.get, "ucal_get") && f(r.canonical, "ucal_getCanonicalTimeZoneID") &&
                   f(r.default_zone, "ucal_getDefaultTimeZone") &&
                   f(r.zone_ids, "ucal_openTimeZoneIDEnumeration") && f(r.next, "uenum_next") &&
                   f(r.enum_close, "uenum_close") && f(r.display_name, "ucal_getTimeZoneDisplayName");
        });
        return icu;
    }
};

std::basic_string<UChar> to_u16(const std::string& s)
{
    std::basic_string<UChar> out;
    for (char c : s)
        out += (UChar)(unsigned char)c;   // zone names are ASCII
    return out;
}

std::string from_u16(const UChar* s, int32_t n)
{
    std::string out;
    for (int32_t i = 0; i < n; ++i)
        out += s[i] < 0x80 ? (char)s[i] : '?';
    return out;
}

constexpr int kUcalGregorian = 1, kUcalZoneOffset = 15, kUcalDstOffset = 16, kUcalShortStandard = 1,
              kUcalShortDst = 3, kUcalZoneCanonicalLocation = 2;

class IcuZone final : public NamedZone
{
public:
    explicit IcuZone(void* cal) : cal_(cal) {}
    ~IcuZone() override { Icu::get_icu().close(cal_); }

    int64_t offset_at(int64_t utc_ms, bool* dst, std::string* abbr) override
    {
        const Icu&                  icu = Icu::get_icu();
        std::lock_guard<std::mutex> lock(mu_);   // a UCalendar is one thread's at a time
        UErrorCode                  st = 0;
        icu.set_millis(cal_, (double)utc_ms, &st);
        const int32_t zone = icu.get(cal_, kUcalZoneOffset, &st);
        const int32_t d    = icu.get(cal_, kUcalDstOffset, &st);
        if (st > 0)
            return 0;
        if (dst)
            *dst = d != 0;
        if (abbr)
        {
            UChar      buf[64];
            UErrorCode s2 = 0;
            const int32_t n = icu.display_name(cal_, d ? kUcalShortDst : kUcalShortStandard, "en", buf, 64, &s2);
            if (s2 <= 0 && n > 0 && n < 64)
            {
                const std::string a = from_u16(buf, n);
                bool              letters = true;
                for (char c : a)
                    letters = letters && ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'));
                if (letters)
                    *abbr = a;
            }
        }
        return (int64_t)zone + d;
    }

private:
    void*      cal_;
    std::mutex mu_;
};

NamedZone* load_icu(const std::string& name)
{
    const Icu& icu = Icu::get_icu();
    if (!icu.ok)
        return nullptr;
    const std::basic_string<UChar> id = to_u16(name);
    UChar      canon[128];
    int8_t     system = 0;
    UErrorCode st     = 0;
    icu.canonical(id.c_str(), (int32_t)id.size(), canon, 128, &system, &st);
    if (st > 0 || !system)
        return nullptr;
    void* cal = icu.open(id.c_str(), (int32_t)id.size(), "en", kUcalGregorian, &st);
    if (st > 0 || !cal)
        return nullptr;
    return new IcuZone(cal);
}
#endif

// An environment variable, "" when it is not set.
std::string env(const char* name)
{
#ifdef _WIN32
    char*  v = nullptr;
    size_t n = 0;
    if (_dupenv_s(&v, &n, name) != 0 || !v)
        return std::string();
    std::string s = v;
    free(v);
    return s;
#else
    const char* v = getenv(name);
    return v ? v : "";
#endif
}

std::string local_zone_name()
{
    if (!env("TZ").empty())
    {
        std::string s = env("TZ");
        if (!s.empty() && s[0] == ':')
            s = s.substr(1);
        const size_t z = s.find("zoneinfo/");
        if (z != std::string::npos)
            s = s.substr(z + 9);
        if (plausible_name(s) && s.find('/') != std::string::npos)
            return s;
    }
#if defined(_WIN32)
    const Icu& icu = Icu::get_icu();
    if (icu.ok)
    {
        UChar      buf[128];
        UErrorCode st = 0;
        const int32_t n = icu.default_zone(buf, 128, &st);
        if (st <= 0 && n > 0 && n < 128)
            return from_u16(buf, n);
    }
    return std::string();
#elif defined(__ANDROID__)
    char value[PROP_VALUE_MAX] = {};
    if (__system_property_get("persist.sys.timezone", value) > 0)
        return value;
    return std::string();
#else
    char buf[512];
    const ssize_t n = readlink("/etc/localtime", buf, sizeof(buf) - 1);
    if (n > 0)
    {
        buf[n] = 0;
        const char* z = strstr(buf, "zoneinfo/");
        if (z)
            return z + 9;
    }
    if (FILE* f = open_read("/etc/timezone"))
    {
        char line[128] = {};
        const bool got = fgets(line, sizeof(line), f) != nullptr;
        fclose(f);
        if (got)
        {
            std::string s = line;
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
                s.pop_back();
            if (plausible_name(s))
                return s;
        }
    }
    return std::string();
#endif
}

// Lends dil_date.cpp the machine's zone by name (the "tttt" token) once this
// file is linked.
struct Hook
{
    Hook() { g_local_zone_name = &local_zone_name; }
};
Hook g_hook;

} // namespace

//-----------------------------------------------------------------------------
// The interface
//-----------------------------------------------------------------------------

int date_zone(const std::string& name)
{
    if (name.empty())
        return 0;
    const int fixed = fixed_zone(name);
    if (fixed >= 0)
        return fixed;
    const int known = find_zone(name);
    if (known >= 0)
        return known;
    if (!plausible_name(name))
        return -1;
    NamedZone* z = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_missing.count(name))
            return -1;
        z = load_tzif_locked(name);
#ifdef _WIN32
        if (!z && g_override.empty())
            z = load_icu(name);
#endif
        if (!z)
        {
            g_missing.insert(name);
            return -1;
        }
    }
    return register_zone(name, 0, z);
}

#ifdef __ANDROID__
// dil_date_internal.h: the machine's zone through the TZif reading above, by its name.
int date_detail::machine_named_zone()
{
    const std::string name = local_zone_name();
    if (name.empty())
        return -1;
    const int z = date_zone(name);
    return z > 0 ? z : -1;
}
#endif

Date date_to_zone(const Date& d, const std::string& zone) { return date_to_zone(d, date_zone(zone)); }

Date date_with_zone(const Date& d, const std::string& zone)
{
    const int z = date_zone(zone);
    if (!d.valid() || z < 0)
        return Date{};
    Date out = d;
    out.zone = z;
    return out;
}

Date date_now_in(const std::string& zone) { return date_to_zone(date_now(), zone); }

std::string date_zone_id(const Date& d)
{
    if (!d.valid())
        return std::string();
    if (d.zone != 0)
        return zone_id(d.zone);
    return local_zone_name();
}

std::string date_local_zone() { return local_zone_name(); }

std::vector<std::string> date_zones()
{
    std::vector<std::string> out;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        resolve_source_locked();
        if (g_bundle)
        {
            for (const auto& e : g_bundle->index)
                if (listed_zone(e.first))
                    out.push_back(e.first);
        }
#ifndef _WIN32
        else if (!g_dir.empty())
            walk_dir(g_dir, std::string(), out, 0);
#else
        else if (g_override.empty())
        {
            const Icu& icu = Icu::get_icu();
            UErrorCode st  = 0;
            if (icu.ok)
                if (void* e = icu.zone_ids(kUcalZoneCanonicalLocation, nullptr, nullptr, &st))
                {
                    int32_t n = 0;
                    while (const char* id = icu.next(e, &n, &st))
                        if (listed_zone(std::string(id, (size_t)n)))
                            out.push_back(std::string(id, (size_t)n));
                    icu.enum_close(e);
                }
        }
#endif
    }
    out.push_back("UTC");
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool date_use_tzdata(const std::string& path)
{
    std::lock_guard<std::mutex> lock(g_mu);
    g_override = path;
    g_resolved = false;
    g_missing.clear();
    resolve_source_locked();
    return path.empty() || g_bundle || !g_dir.empty();
}

} // namespace dil
