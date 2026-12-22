// The cookie jar: one for the process, as a browser has one, and DIL's own
// rather than the platform's.
//
// Doing it here rather than through java.net.CookieManager buys two things.
// The same code stores and sends cookies on the phone and in the desktop
// preview, so a screen that logs in behaves identically in both; and
// persisting the jar is a line in dil::settings rather than a walk through a
// Java CookieStore, which means it is the same file, the same format and the
// same flush as a `persist property`.
//
// Its own translation unit, and installed by a call: an app that never calls
// cookies::enable() links none of this, and the core reaches it only through
// the two function pointers enable() registers.
//
// Threads: the two hooks are called on pool workers, so everything the jar
// holds is under a mutex. Writing the settings store is not -- that belongs to
// the frame thread, which owns the file -- so a change marks the jar dirty and
// a frame-task hook writes it out at the top of the next frame.

#include "dil/net/dil_net.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <mutex>

namespace dil {
namespace net {
namespace cookies {

namespace {

// Where the jar lives in the settings store. One key, one line, so it sits
// beside a screen's `persist property` without treading on it.
const char* const kSettingsKey = "dil.net.cookies";

struct Jar
{
    std::mutex          m;
    std::vector<Cookie> items;
    bool                on      = false;
    bool                persist = false;
    bool                dirty   = false;
};

// Namespace scope, not a function-local static: DIL is built with
// -fno-threadsafe-statics and the hooks run on pool workers. This file is only
// linked into an app that calls cookies::enable(), so an app without cookies
// pays nothing for it.
Jar g_jar;

Jar& jar() { return g_jar; }

// How many a jar keeps, as curl's and the browsers' do: a server cannot grow
// the jar -- and the settings file it is saved in -- without end. The oldest
// go first.
constexpr size_t kPerDomain = 50;
constexpr size_t kTotal     = 3000;

// A literal address rather than a name: IPv4's dotted digits, or an IPv6
// address (the only hosts with a ':'). Such a host has no parent domain to
// widen a cookie to.
bool is_ip_host(const std::string& host)
{
    if (host.find(':') != std::string::npos)
        return true;
    if (host.empty())
        return false;
    for (char c : host)
        if (!((c >= '0' && c <= '9') || c == '.'))
            return false;
    return true;
}

int64_t now_seconds() { return (int64_t)time(nullptr); }

char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

std::string lowered(const std::string& s)
{
    std::string out = s;
    for (char& c : out)
        c = lower(c);
    return out;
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

bool same(const std::string& a, const std::string& b) { return lowered(a) == lowered(b); }

//-----------------------------------------------------------------------------
// Matching, RFC 6265's rules
//-----------------------------------------------------------------------------

// "example.com" covers "a.example.com" and itself; a host-only cookie covers
// only the host it came from.
bool domain_matches(const Cookie& c, const std::string& host)
{
    if (c.domain.empty())
        return false;
    if (c.domain == host)
        return true;
    if (c.host_only)
        return false;
    if (host.size() <= c.domain.size())
        return false;
    // ".example.com" -- the character before the domain has to be the dot, or
    // "notexample.com" would match "example.com".
    return host.compare(host.size() - c.domain.size(), c.domain.size(), c.domain) == 0 &&
           host[host.size() - c.domain.size() - 1] == '.';
}

bool path_matches(const std::string& cookie_path, const std::string& path)
{
    if (cookie_path.empty() || cookie_path == "/")
        return true;
    if (path.compare(0, cookie_path.size(), cookie_path) != 0)
        return false;
    if (path.size() == cookie_path.size())
        return true;
    return cookie_path[cookie_path.size() - 1] == '/' || path[cookie_path.size()] == '/';
}

// The directory a Set-Cookie with no Path belongs to.
std::string default_path(const std::string& path)
{
    const size_t slash = path.rfind('/');
    if (slash == std::string::npos || slash == 0)
        return "/";
    return path.substr(0, slash);
}

//-----------------------------------------------------------------------------
// Dates
//-----------------------------------------------------------------------------

// "Wed, 21 Oct 2015 07:28:00 GMT" and the two older forms, far enough for a
// cookie. Returns 0 -- a session cookie -- for anything it cannot read, which
// is the safe way to be wrong: the cookie then lasts until the app closes
// rather than for ten years.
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
            if (t.size() >= 3 || v > 31)
                year = v;
            else if (!have_day)
            {
                day      = v;
                have_day = true;
            }
            return;
        }
        const std::string lower_token = lowered(t).substr(0, 3);
        for (int i = 0; i < 12; ++i)
            if (lower_token == kMonths[i])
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
        {
            token += c;
        }
    }

    if (!have_day || month < 0 || year < 100 || !have_time)
        return 0;

    // Days since the epoch, by the civil-calendar formula: no timegm(), which
    // is not everywhere, and no timezone, since an HTTP date is always GMT.
    int       y = year;
    const int m = month + 1;
    y -= m <= 2 ? 1 : 0;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + day - 1);
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t  days = (int64_t)era * 146097 + (int64_t)doe - 719468;

    return days * 86400 + hour * 3600 + minute * 60 + second;
}

//-----------------------------------------------------------------------------
// The store, under the lock
//-----------------------------------------------------------------------------

// The caller holds the lock.
void put(Jar& j, const Cookie& c)
{
    for (size_t i = 0; i < j.items.size(); ++i)
    {
        Cookie& e = j.items[i];
        if (e.name != c.name || !same(e.domain, c.domain) || e.path != c.path)
            continue;
        // A cookie already gone is a cookie removed, which is how a server
        // deletes one: the same name with a date in the past.
        if (c.expires != 0 && c.expires <= now_seconds())
            j.items.erase(j.items.begin() + (long)i);
        else
            e = c;
        j.dirty = true;
        return;
    }
    if (c.expires != 0 && c.expires <= now_seconds())
        return;   // already expired and not held: nothing to do

    // Room made first: the oldest of its domain past the per-domain limit,
    // and the oldest of all past the total. New ones go at the back, so the
    // front is always the oldest.
    size_t same_domain = 0;
    for (const Cookie& e : j.items)
        if (same(e.domain, c.domain))
            ++same_domain;
    if (same_domain >= kPerDomain)
        for (size_t i = 0; i < j.items.size(); ++i)
            if (same(j.items[i].domain, c.domain))
            {
                j.items.erase(j.items.begin() + (long)i);
                break;
            }
    if (j.items.size() >= kTotal)
        j.items.erase(j.items.begin());

    j.items.push_back(c);
    j.dirty = true;
}

//-----------------------------------------------------------------------------
// Persistence
//-----------------------------------------------------------------------------
//
// One settings value, one line per cookie, every field escaped, so a value
// holding a tab or a newline survives. Session cookies are not written: they
// are called session cookies because they do not.

std::string serialise(const std::vector<Cookie>& items)
{
    const int64_t now = now_seconds();
    std::string   out;
    for (const Cookie& c : items)
    {
        if (c.session() || c.expires <= now)
            continue;
        out += percent_encode(c.name);
        out += '\t';
        out += percent_encode(c.value);
        out += '\t';
        out += percent_encode(c.domain);
        out += '\t';
        out += percent_encode(c.path);
        out += '\t';
        out += std::to_string(c.expires);
        out += '\t';
        out += (char)('0' + (c.secure ? 1 : 0) + (c.http_only ? 2 : 0) + (c.host_only ? 4 : 0));
        out += '\n';
    }
    return out;
}

void parse_into(const std::string& text, std::vector<Cookie>& out)
{
    const int64_t now = now_seconds();
    size_t        at  = 0;
    while (at < text.size())
    {
        size_t end = text.find('\n', at);
        if (end == std::string::npos)
            end = text.size();
        const std::string line = text.substr(at, end - at);
        at                     = end + 1;
        if (line.empty())
            continue;

        std::string fields[6];
        size_t      field = 0, from = 0;
        for (size_t i = 0; i <= line.size() && field < 6; ++i)
        {
            if (i == line.size() || line[i] == '\t')
            {
                fields[field++] = line.substr(from, i - from);
                from            = i + 1;
            }
        }
        if (field < 6)
            continue;

        Cookie c;
        c.name    = percent_decode(fields[0]);
        c.value   = percent_decode(fields[1]);
        c.domain  = percent_decode(fields[2]);
        c.path    = percent_decode(fields[3]);
        c.expires = (int64_t)atoll(fields[4].c_str());
        const int flags = fields[5].empty() ? 0 : fields[5][0] - '0';
        c.secure    = (flags & 1) != 0;
        c.http_only = (flags & 2) != 0;
        c.host_only = (flags & 4) != 0;

        if (c.name.empty() || c.domain.empty() || c.expires <= now)
            continue;
        out.push_back(c);
    }
}

// The frame thread's end: the jar is written when it has changed, and never
// from a worker, because the settings file is the frame thread's.
void flush_if_dirty()
{
    Jar&        j = jar();
    std::string text;
    {
        std::lock_guard<std::mutex> lock(j.m);
        if (!j.persist || !j.dirty)
            return;
        j.dirty = false;
        text    = serialise(j.items);
    }
    dil::settings::set_string(kSettingsKey, text);
}

//-----------------------------------------------------------------------------
// What the core calls
//-----------------------------------------------------------------------------

void apply_hook(const std::string& url, Headers& out)
{
    const std::string line = header_for(url);
    if (line.empty())
        return;

    // Added to whatever the request set itself, rather than replacing it: a
    // request may carry a cookie of its own for one call.
    if (const std::string* had = out.find("Cookie"))
        out.set("Cookie", *had + "; " + line);
    else
        out.set("Cookie", line);
}

void store_hook(const std::string& url, const Headers& in)
{
    for (const std::string& line : in.all("Set-Cookie"))
        set_from(url, line);

    // Nothing is written here: this runs on a worker. dil::wake_host() has
    // already been called for whatever else the response carries, and the
    // frame that follows writes the jar.
}

} // namespace

//-----------------------------------------------------------------------------
// The jar
//-----------------------------------------------------------------------------

void enable(bool persist)
{
    Jar& j = jar();
    {
        std::lock_guard<std::mutex> lock(j.m);
        j.on      = true;
        j.persist = persist;
    }

    // Always reads the store, even if the jar was already on: enable(true) is
    // "the jar and the store are the same thing from now on", and an app that
    // opens a different settings file and enables again means the one it just
    // opened.
    if (persist)
    {
        const std::string text = dil::settings::get_string(kSettingsKey, std::string());
        std::vector<Cookie> loaded;
        parse_into(text, loaded);
        {
            std::lock_guard<std::mutex> lock(j.m);
            for (const Cookie& c : loaded)
                put(j, c);
            j.dirty = false;   // it came from the store; there is nothing to write back
        }

        static bool hooked = false;
        if (!hooked)
        {
            hooked = true;
            dil::add_frame_task_hook(&flush_if_dirty);
        }
    }

    detail::set_cookie_hooks(&apply_hook, &store_hook);
}

bool enabled()
{
    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    return j.on;
}

std::string header_for(const std::string& url)
{
    Url u;
    if (!Url::parse(url, u))
        return std::string();

    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    if (!j.on)
        return std::string();

    const int64_t now = now_seconds();
    std::string   out;
    for (size_t i = 0; i < j.items.size();)
    {
        const Cookie& c = j.items[i];
        if (!c.session() && c.expires <= now)
        {
            j.items.erase(j.items.begin() + (long)i);
            j.dirty = true;
            continue;
        }
        ++i;
        if (c.secure && !u.secure())
            continue;
        if (!domain_matches(c, u.host))
            continue;
        if (!path_matches(c.path, u.path))
            continue;
        if (!out.empty())
            out += "; ";
        out += c.name;
        out += '=';
        out += c.value;
    }
    return out;
}

void set_from(const std::string& url, const std::string& set_cookie)
{
    Url u;
    if (!Url::parse(url, u))
        return;

    Cookie c;
    c.domain    = u.host;
    c.host_only = true;
    c.path      = default_path(u.path);

    // name=value first, then the attributes, each after a ';'.
    size_t at   = set_cookie.find(';');
    std::string pair = trimmed(at == std::string::npos ? set_cookie : set_cookie.substr(0, at));
    const size_t eq  = pair.find('=');
    if (eq == std::string::npos)
        return;
    c.name  = trimmed(pair.substr(0, eq));
    c.value = trimmed(pair.substr(eq + 1));
    if (c.name.empty())
        return;
    // A quoted value keeps its quotes on the wire, so it keeps them here.

    int64_t max_age     = 0;
    bool    have_maxage = false;

    while (at != std::string::npos)
    {
        const size_t next = set_cookie.find(';', at + 1);
        std::string  attr = trimmed(set_cookie.substr(at + 1, next == std::string::npos
                                                                 ? std::string::npos
                                                                 : next - at - 1));
        at                = next;
        if (attr.empty())
            continue;

        std::string name = attr, value;
        const size_t split = attr.find('=');
        if (split != std::string::npos)
        {
            name  = trimmed(attr.substr(0, split));
            value = trimmed(attr.substr(split + 1));
        }

        if (same(name, "Domain") && !value.empty())
        {
            if (value[0] == '.')
                value = value.substr(1);
            std::string domain = lowered(value);
            while (!domain.empty() && domain.back() == '.')
                domain.pop_back();
            if (domain.empty())
                continue;
            if (domain == u.host)
            {
                // Its own name: allowed, but still host-only when that name is
                // an address or a single label, which have nothing beneath them.
                if (!is_ip_host(domain) && domain.find('.') != std::string::npos)
                    c.host_only = false;
                c.domain = domain;
                continue;
            }
            // Widening is refused outright -- the whole cookie, as RFC 6265
            // says -- when the host is an address, when the domain is a single
            // label ("com", "localhost"), or when the host is not inside it.
            // curl's rule rather than the public suffix list: "co.uk" still
            // gets through, "com" does not.
            const bool inside = u.host.size() > domain.size() &&
                                u.host.compare(u.host.size() - domain.size(), domain.size(), domain) == 0 &&
                                u.host[u.host.size() - domain.size() - 1] == '.';
            if (!inside || is_ip_host(u.host) || domain.find('.') == std::string::npos)
                return;
            c.domain    = domain;
            c.host_only = false;
        }
        else if (same(name, "Path") && !value.empty() && value[0] == '/')
            c.path = value;
        else if (same(name, "Max-Age") && !value.empty())
        {
            max_age     = (int64_t)atoll(value.c_str());
            have_maxage = true;
        }
        else if (same(name, "Expires") && !value.empty() && !have_maxage)
            c.expires = parse_http_date(value);
        else if (same(name, "Secure"))
            c.secure = true;
        else if (same(name, "HttpOnly"))
            c.http_only = true;
    }

    // A Secure cookie is for https, and only https may set one: plain http
    // could otherwise overwrite a login cookie it can never read.
    if (c.secure && !u.secure())
        return;

    // Max-Age wins over Expires, and a negative one means "gone now".
    if (have_maxage)
        c.expires = max_age <= 0 ? now_seconds() - 1 : now_seconds() + max_age;

    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    if (j.on)
        put(j, c);
}

void set(const Cookie& c)
{
    if (c.name.empty() || c.domain.empty())
        return;
    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    put(j, c);
}

std::vector<Cookie> all()
{
    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    return j.items;
}

size_t count()
{
    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    return j.items.size();
}

// Empties the jar in memory and marks it for writing, like every other change
// -- the store is written by the frame thread's hook, or by flush().
void clear()
{
    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    j.items.clear();
    j.dirty = true;
}

void clear_session()
{
    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    for (size_t i = 0; i < j.items.size();)
    {
        if (j.items[i].session())
            j.items.erase(j.items.begin() + (long)i);
        else
            ++i;
    }
}

bool flush()
{
    flush_if_dirty();
    Jar&                        j = jar();
    std::lock_guard<std::mutex> lock(j.m);
    if (!j.persist)
        return true;   // nothing to keep, so nothing is out of date
    return dil::settings::flush();
}

} // namespace cookies
} // namespace net
} // namespace dil
