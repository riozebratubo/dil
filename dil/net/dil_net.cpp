// dil::net, the part that is the same everywhere.
//
// URLs, headers, escaping, the redirect rule, the retry rule, the worker pool,
// and the queue that hands everything a request has to say -- a chunk, a step
// of progress, the answer itself -- back to the frame thread in order. What
// actually speaks HTTP is a backend in its own translation unit --
// dil_net_android.cpp, dil_net_desktop.cpp -- reached through
// net::backend::perform().
//
// The Client, the cookie jar and the body builders are not here, and that is
// deliberate: each is its own translation unit, reached only if the app names
// it, so a request made with get() links none of them.
//
// Nothing here throws; see dil_net.h.

#include "dil/net/dil_net.h"

#include "dil/runtime/dil.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#if defined(_WIN32)
#include <direct.h>
#include <wchar.h>
// Declared rather than <windows.h>, whose macros the runtime headers do not survive.
extern "C" __declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned, unsigned long, const char*, int,
                                                                   wchar_t*, int);
#endif

namespace dil {
namespace net {

//-----------------------------------------------------------------------------
// Files by UTF-8 path
//-----------------------------------------------------------------------------

namespace detail {

#if defined(_WIN32)
namespace {
std::wstring wide(const std::string& s)
{
    const int    n = MultiByteToWideChar(65001u /* CP_UTF8 */, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring w(n > 0 ? (size_t)n : 0, L' ');
    if (n > 0)
        MultiByteToWideChar(65001u, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}
} // namespace

FILE* open_file(const std::string& path, const char* mode)
{
    return _wfopen(wide(path).c_str(), wide(mode).c_str());
}
void remove_file(const std::string& path) { _wremove(wide(path).c_str()); }
int  path_kind(const std::string& path)
{
    struct _stat64 st = {};
    if (path.empty() || _wstat64(wide(path).c_str(), &st) != 0)
        return 0;
    return (st.st_mode & S_IFMT) == S_IFDIR ? 2 : (st.st_mode & S_IFMT) == S_IFREG ? 1 : 0;
}
bool make_dir(const std::string& path) { return _wmkdir(wide(path).c_str()) == 0 || path_kind(path) == 2; }
#else
FILE* open_file(const std::string& path, const char* mode) { return fopen(path.c_str(), mode); }
void  remove_file(const std::string& path) { ::remove(path.c_str()); }
int   path_kind(const std::string& path)
{
    struct stat st;
    if (path.empty() || stat(path.c_str(), &st) != 0)
        return 0;
    return (st.st_mode & S_IFMT) == S_IFDIR ? 2 : (st.st_mode & S_IFMT) == S_IFREG ? 1 : 0;
}
bool make_dir(const std::string& path) { return mkdir(path.c_str(), 0775) == 0 || path_kind(path) == 2; }
#endif

} // namespace detail

namespace {

double now_ms()
{
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(clock::now().time_since_epoch()).count();
}

char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

std::string lowered(const std::string& s)
{
    std::string out = s;
    for (char& c : out)
        c = lower(c);
    return out;
}

} // namespace

//-----------------------------------------------------------------------------
// Names
//-----------------------------------------------------------------------------

const char* method_name(Method m)
{
    switch (m)
    {
    case Method::Get:    return "GET";
    case Method::Head:   return "HEAD";
    case Method::Post:   return "POST";
    case Method::Put:    return "PUT";
    case Method::Patch:  return "PATCH";
    case Method::Delete: return "DELETE";
    }
    return "GET";
}

bool method_is_idempotent(Method m)
{
    return m == Method::Get || m == Method::Head || m == Method::Put || m == Method::Delete;
}

const char* error_name(Error e)
{
    switch (e)
    {
    case Error::None:             return "none";
    case Error::BadUrl:           return "bad url";
    case Error::Offline:          return "offline";
    case Error::Resolve:          return "resolve";
    case Error::Connect:          return "connect";
    case Error::Timeout:          return "timeout";
    case Error::Tls:              return "tls";
    case Error::Io:               return "io";
    case Error::TooManyRedirects: return "too many redirects";
    case Error::Cancelled:        return "cancelled";
    case Error::Unsupported:      return "unsupported";
    case Error::Internal:         return "internal";
    }
    return "internal";
}

std::string Response::summary() const
{
    char buf[64];
    if (error != Error::None)
        return std::string(error_name(error)) + (message.empty() ? "" : ": " + message);
    snprintf(buf, sizeof buf, "%d ", status);
    return std::string(buf) + status_text;
}

float Progress::fraction() const
{
    // The download once anything is coming back, the upload before that: one
    // bar, showing whichever half is actually moving.
    if (received > 0 || to_receive > 0)
        return to_receive > 0 ? (float)((double)received / (double)to_receive) : -1.0f;
    if (to_send > 0)
        return (float)((double)sent / (double)to_send);
    return -1.0f;
}

//-----------------------------------------------------------------------------
// Escaping, base64, queries
//-----------------------------------------------------------------------------

std::string percent_encode(const std::string& s, const char* keep)
{
    static const char* kHex = "0123456789ABCDEF";
    std::string        out;
    out.reserve(s.size());
    for (unsigned char c : s)
    {
        const bool plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                           (c >= '0' && c <= '9') || (keep && strchr(keep, (char)c) && c);
        if (plain)
            out += (char)c;
        else
        {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0xF];
        }
    }
    return out;
}

std::string percent_decode(const std::string& s)
{
    auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };

    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '%' && i + 2 < s.size())
        {
            const int a = hex(s[i + 1]), b = hex(s[i + 2]);
            if (a >= 0 && b >= 0)
            {
                out += (char)(a * 16 + b);
                i += 2;
                continue;
            }
        }
        out += s[i];
    }
    return out;
}

namespace {
const char* const kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
}

std::string base64_encode(const std::string& bytes)
{
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    size_t i = 0;
    for (; i + 3 <= bytes.size(); i += 3)
    {
        const unsigned v = ((unsigned char)bytes[i] << 16) | ((unsigned char)bytes[i + 1] << 8) |
                           (unsigned char)bytes[i + 2];
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += kB64[(v >> 6) & 63];
        out += kB64[v & 63];
    }
    if (i < bytes.size())
    {
        const bool     two = (bytes.size() - i) == 2;
        const unsigned v   = ((unsigned char)bytes[i] << 16) |
                           (two ? ((unsigned char)bytes[i + 1] << 8) : 0u);
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += two ? kB64[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

bool base64_decode(const std::string& text, std::string& out)
{
    auto index = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+' || c == '-') return 62;   // '-' and '_': the URL-safe alphabet
        if (c == '/' || c == '_') return 63;
        return -1;
    };

    out.clear();
    unsigned acc  = 0;
    int      bits = 0;
    for (char c : text)
    {
        if (c == '=' || c == '\r' || c == '\n' || c == ' ' || c == '\t')
            continue;
        const int v = index(c);
        if (v < 0)
            return false;
        acc  = (acc << 6) | (unsigned)v;
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            out += (char)((acc >> bits) & 0xFF);
        }
    }
    return true;
}

std::string query_string(const Fields& fields)
{
    std::string out;
    for (const auto& f : fields)
    {
        if (!out.empty())
            out += '&';
        out += percent_encode(f.first);
        out += '=';
        out += percent_encode(f.second);
    }
    return out;
}

//-----------------------------------------------------------------------------
// URLs
//-----------------------------------------------------------------------------

bool Url::parse(const std::string& text, Url& out)
{
    out = Url{};

    // A control character (CR and LF among them) has no place in a URL, and
    // written onto a request line it would end the line there and start
    // headers of its own.
    for (char c : text)
        if ((unsigned char)c < 0x20 || c == 0x7f)
            return false;

    const size_t scheme_end = text.find("://");
    if (scheme_end == std::string::npos || scheme_end == 0)
        return false;
    out.scheme = lowered(text.substr(0, scheme_end));
    for (char c : out.scheme)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.'))
            return false;

    size_t       p   = scheme_end + 3;
    const size_t end = text.size();

    // The authority runs to the first '/', '?' or '#'.
    size_t auth_end = end;
    for (size_t i = p; i < end; ++i)
        if (text[i] == '/' || text[i] == '?' || text[i] == '#')
        {
            auth_end = i;
            break;
        }

    std::string authority = text.substr(p, auth_end - p);
    p                     = auth_end;
    if (authority.find(' ') != std::string::npos)
        return false;

    const size_t at = authority.rfind('@');
    if (at != std::string::npos)
    {
        const std::string userinfo = authority.substr(0, at);
        authority                  = authority.substr(at + 1);
        const size_t colon         = userinfo.find(':');
        out.user     = percent_decode(colon == std::string::npos ? userinfo : userinfo.substr(0, colon));
        out.password = colon == std::string::npos ? std::string() : percent_decode(userinfo.substr(colon + 1));
    }

    // An IPv6 literal keeps its brackets, and its colons are not the port's.
    size_t port_colon = std::string::npos;
    if (!authority.empty() && authority[0] == '[')
    {
        const size_t close = authority.find(']');
        if (close == std::string::npos)
            return false;
        if (close + 1 < authority.size() && authority[close + 1] == ':')
            port_colon = close + 1;
    }
    else
    {
        port_colon = authority.find(':');
    }

    if (port_colon != std::string::npos)
    {
        const std::string digits = authority.substr(port_colon + 1);
        if (digits.empty())
            return false;
        int port = 0;
        for (char c : digits)
        {
            if (c < '0' || c > '9')
                return false;
            port = port * 10 + (c - '0');
            if (port > 65535)
                return false;
        }
        out.port = port;
        authority.resize(port_colon);
    }

    out.host = lowered(authority);
    if (out.host.empty())
        return false;

    // Path, query, fragment.
    size_t hash = text.find('#', p);
    if (hash != std::string::npos)
        out.fragment = text.substr(hash + 1);
    else
        hash = end;

    size_t question = text.find('?', p);
    if (question != std::string::npos && question < hash)
    {
        out.query = text.substr(question + 1, hash - question - 1);
        out.path  = text.substr(p, question - p);
    }
    else
    {
        out.path = text.substr(p, hash - p);
    }
    if (out.path.empty())
        out.path = "/";
    return true;
}

int Url::effective_port() const
{
    if (port)
        return port;
    if (scheme == "https")
        return 443;
    if (scheme == "http")
        return 80;
    return 0;
}

std::string Url::origin() const
{
    std::string out = scheme + "://" + host;
    const bool default_port = (scheme == "https" && port == 443) || (scheme == "http" && port == 80);
    if (port && !default_port)
        out += ":" + std::to_string(port);
    return out;
}

std::string Url::str() const
{
    std::string out = scheme + "://";
    if (!user.empty())
    {
        out += percent_encode(user);
        if (!password.empty())
            out += ":" + percent_encode(password);
        out += '@';
    }
    out += host;
    const bool default_port = (scheme == "https" && port == 443) || (scheme == "http" && port == 80);
    if (port && !default_port)
        out += ":" + std::to_string(port);
    out += path.empty() ? "/" : path;
    if (!query.empty())
        out += "?" + query;
    if (!fragment.empty())
        out += "#" + fragment;
    return out;
}

void Url::add_param(const std::string& name, const std::string& value)
{
    if (!query.empty())
        query += '&';
    query += percent_encode(name);
    query += '=';
    query += percent_encode(value);
}

bool Url::resolve(const Url& base, const std::string& ref, Url& out)
{
    if (ref.empty())
    {
        // The same document (RFC 3986 5.2.2): its query stays, a fragment
        // is the reference's own, and an empty one has none.
        out          = base;
        out.fragment = std::string();
        return !base.host.empty();
    }
    for (char c : ref)
        if ((unsigned char)c < 0x20 || c == 0x7f)
            return false;   // as Url::parse: never onto a request line

    // An absolute reference stands on its own.
    if (Url::parse(ref, out))
        return true;

    if (base.host.empty())
        return false;

    // "mailto:x", "g:h": a scheme of its own makes the reference absolute
    // (RFC 3986 4.2: a relative path cannot have a ':' in its first segment),
    // and one with no "//host" is nothing a Url holds -- not a path to glue
    // onto the base's.
    {
        size_t i = 0;
        const auto alpha = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
        if (alpha(ref[0]))
        {
            while (i < ref.size() && (alpha(ref[i]) || (ref[i] >= '0' && ref[i] <= '9') || ref[i] == '+' ||
                                      ref[i] == '-' || ref[i] == '.'))
                ++i;
            if (i < ref.size() && ref[i] == ':')
                return false;
        }
    }

    out          = base;
    out.fragment = std::string();
    // RFC 3986 5.2.2: a reference with no path keeps the base's query unless
    // it has one of its own -- "#top" is the same page, query and all; a
    // reference with a path brings its own query or none.
    if (ref[0] != '#' && ref[0] != '?')
        out.query = std::string();

    std::string rest = ref;

    // "//host/path" -- the scheme is inherited, nothing else is.
    if (rest.size() >= 2 && rest[0] == '/' && rest[1] == '/')
        return Url::parse(base.scheme + ":" + rest, out);

    const size_t hash = rest.find('#');
    if (hash != std::string::npos)
    {
        out.fragment = rest.substr(hash + 1);
        rest.resize(hash);
    }
    const size_t question = rest.find('?');
    if (question != std::string::npos)
    {
        out.query = rest.substr(question + 1);
        rest.resize(question);
    }

    if (rest.empty())
        return true;   // same path, new query or fragment

    if (rest[0] == '/')
        out.path = rest;
    else
    {
        // Relative to the directory the base's path is in.
        std::string dir  = base.path;
        const size_t cut = dir.rfind('/');
        dir.resize(cut == std::string::npos ? 0 : cut + 1);
        if (dir.empty())
            dir = "/";
        out.path = dir + rest;
    }

    // Flatten "." and ".." the way a browser does (RFC 3986's
    // remove_dot_segments), so a server never sees them: in a rooted path too,
    // and a last "." or ".." leaves the directory, "/a/b/.." is "/a/" (dilc
    // review 2026-10-28b; dilc's joined_url() prints the same).
    std::vector<std::string> parts;
    size_t                   i = 1;   // the path always starts with '/'
    while (i <= out.path.size())
    {
        const size_t slash = out.path.find('/', i);
        const size_t stop  = slash == std::string::npos ? out.path.size() : slash;
        std::string  seg   = out.path.substr(i, stop - i);
        if (seg == "..")
        {
            if (!parts.empty())
                parts.pop_back();
        }
        else if (seg != ".")
        {
            parts.push_back(seg);
        }
        if (slash == std::string::npos)
        {
            if (seg == "." || seg == "..")
                parts.push_back(std::string());   // the directory it named: a '/' to end on
            break;
        }
        i = slash + 1;
    }
    out.path = "/";
    for (size_t k = 0; k < parts.size(); ++k)
    {
        out.path += parts[k];
        if (k + 1 < parts.size())
            out.path += '/';
    }
    return true;
}

//-----------------------------------------------------------------------------
// Headers
//-----------------------------------------------------------------------------

bool Headers::same_name(const std::string& a, const std::string& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i]))
            return false;
    return true;
}

void Headers::set(const std::string& name, const std::string& value)
{
    bool written = false;
    for (size_t i = 0; i < entries_.size();)
    {
        if (!same_name(entries_[i].name, name))
        {
            ++i;
            continue;
        }
        if (!written)
        {
            entries_[i].value = value;
            written           = true;
            ++i;
        }
        else
        {
            entries_.erase(entries_.begin() + (long)i);
        }
    }
    if (!written)
        entries_.push_back(Entry{ name, value });
}

void Headers::add(const std::string& name, const std::string& value)
{
    entries_.push_back(Entry{ name, value });
}

void Headers::remove(const std::string& name)
{
    for (size_t i = 0; i < entries_.size();)
    {
        if (same_name(entries_[i].name, name))
            entries_.erase(entries_.begin() + (long)i);
        else
            ++i;
    }
}

const std::string* Headers::find(const std::string& name) const
{
    for (const Entry& e : entries_)
        if (same_name(e.name, name))
            return &e.value;
    return nullptr;
}

std::string Headers::value(const std::string& name, const std::string& fallback) const
{
    const std::string* v = find(name);
    return v ? *v : fallback;
}

std::vector<std::string> Headers::all(const std::string& name) const
{
    std::vector<std::string> out;
    for (const Entry& e : entries_)
        if (same_name(e.name, name))
            out.push_back(e.value);
    return out;
}

//-----------------------------------------------------------------------------
// Putting a request together
//-----------------------------------------------------------------------------

Request& Request::param(const std::string& name, const std::string& value)
{
    url += (url.find('?') == std::string::npos) ? '?' : '&';
    url += percent_encode(name);
    url += '=';
    url += percent_encode(value);
    return *this;
}

//-----------------------------------------------------------------------------
// Logging
//-----------------------------------------------------------------------------

namespace {

// -1 = follow the platform (the debug.dil.net property), 0/1 = told to.
std::atomic<int> g_log_override{ -1 };

} // namespace

void set_logging(bool on) { g_log_override.store(on ? 1 : 0, std::memory_order_relaxed); }

bool logging()
{
    const int forced = g_log_override.load(std::memory_order_relaxed);
    if (forced >= 0)
        return forced != 0;
    return backend::log_enabled();
}

namespace {

// One "dilnet" line, handed to the backend's logger -- logcat on Android,
// stderr on the desktop.
void log_line(const char* fmt, ...)
{
    char    buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    backend::log(buf);
}

} // namespace

//-----------------------------------------------------------------------------
// The cookie jar's two moments
//-----------------------------------------------------------------------------
//
// Function pointers rather than calls into the jar, so that this translation
// unit carries no reference to dil_net_cookies.cpp: an app that never calls
// cookies::enable() links no jar, no parser and no settings store.

namespace {

detail::CookieApply g_cookie_apply = nullptr;
detail::CookieStore g_cookie_store = nullptr;

} // namespace

namespace detail {

void set_cookie_hooks(CookieApply apply, CookieStore store)
{
    g_cookie_apply = apply;
    g_cookie_store = store;
}

} // namespace detail

//-----------------------------------------------------------------------------
// Digest authentication and the two-phase timeout: the same trick
//-----------------------------------------------------------------------------
//
// Both live in translation units of their own (dil_net_digest.cpp,
// dil_net_watchdog.cpp), and reach this one only through what they install
// here when they are linked, so a request that uses neither carries neither.

namespace {

detail::AuthPre          g_auth_pre    = nullptr;
detail::AuthAnswer       g_auth_answer = nullptr;
const detail::WatchHooks* g_watch      = nullptr;

} // namespace

namespace detail {

void set_auth_hooks(AuthPre pre, AuthAnswer answer)
{
    g_auth_pre    = pre;
    g_auth_answer = answer;
}

void set_watch_hooks(const WatchHooks* hooks) { g_watch = hooks; }

} // namespace detail

//-----------------------------------------------------------------------------
// The HTTP cache: the same trick again
//-----------------------------------------------------------------------------
//
// dil_net_cache.cpp installs this from cache::enable(). Until then it is null
// and a request is exactly what it was before there was a cache.

namespace {

const detail::CacheHooks* g_cache = nullptr;

} // namespace

namespace detail {

void set_cache_hooks(const CacheHooks* hooks) { g_cache = hooks; }

} // namespace detail

//-----------------------------------------------------------------------------
// Proxy credentials: and again
//-----------------------------------------------------------------------------

namespace {

const detail::ProxyHooks* g_proxy = nullptr;

// "http://user:password@host:port" -> the credentials into their own fields,
// and the proxy without them, so that no backend ever has to know a proxy
// string may carry them. True if there were any.
bool split_proxy_credentials(Request& r)
{
    const size_t at = r.proxy.rfind('@');
    if (at == std::string::npos)
        return false;
    const size_t scheme = r.proxy.find("://");
    const size_t from   = scheme == std::string::npos || scheme > at ? 0 : scheme + 3;
    const std::string who = r.proxy.substr(from, at - from);
    const size_t colon    = who.find(':');
    if (r.proxy_user.empty())
    {
        r.proxy_user     = percent_decode(colon == std::string::npos ? who : who.substr(0, colon));
        r.proxy_password = colon == std::string::npos ? std::string() : percent_decode(who.substr(colon + 1));
    }
    r.proxy = r.proxy.substr(0, from) + r.proxy.substr(at + 1);
    return true;
}

} // namespace

namespace detail {

void set_proxy_hooks(const ProxyHooks* hooks) { g_proxy = hooks; }

void apply_cookies(const std::string& url, Headers& out, cookies::Jar* jar)
{
    if (g_cookie_apply)
        g_cookie_apply(url, out, jar);
}

void store_cookies(const std::string& url, const Headers& in, cookies::Jar* jar)
{
    if (g_cookie_store)
        g_cookie_store(url, in, jar);
}

void fill_proxy_credentials(Request& r)
{
    split_proxy_credentials(r);
    if (g_proxy && r.proxy_user.empty())
        g_proxy->fill(r);
}

} // namespace detail

//-----------------------------------------------------------------------------
// One exchange: the state a hop's bytes move through
//-----------------------------------------------------------------------------
//
// This is what backend::Transfer's ctx points at. It is on the worker's stack
// for the whole of a request, redirects and retries included, and everything
// the backend calls goes through the statics below it.

namespace detail {
struct Call;
}
using detail::Call;

namespace {

void call_ref(Call* c);
void call_unref(Call* c);
void queue_chunk(Call* c, const uint8_t* data, size_t n);
void queue_progress(Call* c);
void record_progress(Call* c, const Progress& p);
bool wait_for_room(Call* c);

// 16 KB in, 16 KB out: big enough that the per-call cost is not the cost,
// small enough to keep a cancel responsive and a chunk handler useful.
constexpr size_t kBlock = 16 * 1024;

// How much of a redirect's own body is worth keeping before it is clear the
// body is not what was asked for.
constexpr size_t kRedirectBodyCap = 64 * 1024;

struct Exchange
{
    const Request* req  = nullptr;
    Response*      out  = nullptr;
    Call*          call = nullptr;   // null for a synchronous send()

    // Where the answer goes, when it is not Response::body.
    FILE*       file = nullptr;
    std::string file_path;

    // Where the request's body comes from.
    const std::string* mem    = nullptr;
    size_t             mem_at = 0;
    FILE*              up     = nullptr;
    BodySource         source;

    Progress prog;
    bool     to_chunks        = false;   // the app asked for the body in pieces
    bool     to_file          = false;
    bool     chunks_delivered = false;   // at least one piece is the app's now

    // When the answering half of this hop started and when it last moved, so
    // that Response::receiving_ms can say how long the body took on its own.
    // Reset per hop, since only the last one is the answer.
    double recv_first = -1.0;
    double recv_last  = -1.0;
    void   note_bytes();

    // The two-phase timeout. `watch` is this hop's clock, when it has one;
    // `timed_out` is 0, or the phase that ran out plus one, written by the
    // watchdog's thread. `poll_saw_timeout` is set when a backend that polls
    // cancelled() was told to stop for that reason, which is how a hop that
    // ended quietly is still known to have been cut short. `first_ms` and
    // `stall_ms` are what the two phases were, for the message.
    detail::Watch*   watch = nullptr;
    std::atomic<int> timed_out{ 0 };
    bool             poll_saw_timeout = false;
    int              first_ms         = 0;
    int              stall_ms         = 0;

    // Whether a 401 to this hop is going to be answered, so that its body is
    // not the app's to receive.
    bool auth_may_answer = false;

    // The HTTP cache's copy of this hop's body, taken as it passes whatever
    // else happens to it (a file, a chunk handler), so an answer that was
    // streamed can still be stored. Off (null) when the hop is not cacheable;
    // `tee_over` once the body outgrew what the cache would keep.
    std::string* tee      = nullptr;
    size_t       tee_cap  = 0;
    bool         tee_over = false;

    // Where a synchronous send() registers what can abort it; an async call
    // has the same slot on its Call. Only the watchdog ever uses this one.
    std::mutex abort_lock;
    void*      abort_target = nullptr;
    void (*abort_fn)(void*) = nullptr;

    // Set when the transfer should stop: cancelled, or a file that will not
    // take any more.
    bool  stopped = false;
    Error stop_error = Error::None;
    std::string stop_message;

    bool cancelled() const;
    void note_sent(int64_t n, int64_t total);
    void note_received(int64_t n, int64_t total);
    void report_progress();
    bool take(const uint8_t* data, size_t n);
    size_t give(uint8_t* buf, size_t cap);
    size_t body_failed(const std::string& why);

    // Between attempts and between hops.
    bool  open_body();        // the upload side, from the start
    void  close_body();
    bool  open_file();
    void  finish_file(bool keep);
    void  reset_counts();
};

//-- the upload side ----------------------------------------------------------

// The size of an open file, in 64 bits: ftell()'s long is 32 on Windows and on
// a 32-bit phone, and a file of 2 GiB or more came out as -1 there.
static int64_t stream_length(FILE* f)
{
#ifdef _WIN32
    struct _stat64 st;
    return _fstat64(_fileno(f), &st) == 0 ? (int64_t)st.st_size : -1;
#else
    struct stat st;
    return fstat(fileno(f), &st) == 0 ? (int64_t)st.st_size : -1;
#endif
}

bool Exchange::open_body()
{
    close_body();
    mem    = nullptr;
    mem_at = 0;
    source = BodySource();

    if (!req->upload_from.empty())
    {
        up = detail::open_file(req->upload_from, "rb");
        if (!up)
        {
            stopped      = true;
            stop_error   = Error::Io;
            stop_message = "cannot read " + req->upload_from;
            return false;
        }
        return true;
    }
    if (req->body_open)
    {
        // A fresh one for this send: the body from its first byte.
        source = req->body_open();
        if (!source)
        {
            stopped      = true;
            stop_error   = Error::Io;
            stop_message = "the request body cannot be read again";
            return false;
        }
        return true;
    }
    if (req->body_source)
    {
        source = req->body_source;
        return true;
    }
    mem = &req->body;
    return true;
}

void Exchange::close_body()
{
    if (up)
    {
        fclose(up);
        up = nullptr;
    }
}

// What a body that cannot be read ends as: the hop stops, with this error,
// rather than sending a short body the server would take as the whole of it.
size_t Exchange::body_failed(const std::string& why)
{
    stopped      = true;
    stop_error   = Error::Io;
    stop_message = why;
    return 0;
}

size_t Exchange::give(uint8_t* buf, size_t cap)
{
    if (stopped)
        return 0;
    if (up)
    {
        const size_t n = fread(buf, 1, cap, up);
        if (n == 0 && ferror(up))
            return body_failed("cannot read " + req->upload_from);
        return n;
    }
    if (source)
    {
        const size_t n = source(buf, cap);
        if (n == kBodyFailed)
            return body_failed("the request's body could not be read (a file it sends is missing or changed)");
        return n > cap ? cap : n;
    }
    if (mem)
    {
        const size_t left = mem->size() - mem_at;
        const size_t n    = left < cap ? left : cap;
        if (n)
            memcpy(buf, mem->data() + mem_at, n);
        mem_at += n;
        return n;
    }
    return 0;
}

//-- the download side --------------------------------------------------------

bool Exchange::open_file()
{
    if (file)
        return true;
    file = detail::open_file(req->download_to, "wb");
    if (!file)
    {
        stopped      = true;
        stop_error   = Error::Io;
        stop_message = "cannot write " + req->download_to;
        return false;
    }
    file_path = req->download_to;
    return true;
}

void Exchange::finish_file(bool keep)
{
    if (!file)
        return;
    fclose(file);
    file = nullptr;
    if (keep)
        out->saved_to = file_path;
    else if (!file_path.empty())
        detail::remove_file(file_path);   // a part of a file is worse than none
}

void Exchange::reset_counts()
{
    prog.sent       = 0;
    prog.to_send    = -1;
    prog.received   = 0;
    prog.to_receive = -1;
    prog.status     = 0;
    finish_file(false);
}

//-- what the backend calls ---------------------------------------------------
//
// cancelled() is further down, once Call is a complete type.

void Exchange::note_sent(int64_t n, int64_t total)
{
    prog.sent    = n;
    prog.to_send = total;
    out->uploaded = n;
    // The server is being talked to, so it is not silent: the first-byte
    // clock counts from the last time this happened.
    if (watch)
        g_watch->touch(watch);
    record_progress(call, prog);
    report_progress();
}

// Progress to the app: queued for the frame thread when there is a Call, and
// run here, inline, for a synchronous send(), which has none (dil_net.h says
// so; queue_progress() of a null Call did nothing -- review 2026-11-05b).
void Exchange::report_progress()
{
    if (!req->on_progress)
        return;
    if (call)
        queue_progress(call);
    else
        req->on_progress(prog);
}

// The clock on the answering half. Called from both places bytes are seen: a
// backend that reports progress and one that only pushes.
void Exchange::note_bytes()
{
    const double t = now_ms();
    if (recv_first < 0.0)
        recv_first = t;
    recv_last = t;
    if (watch)
        g_watch->touch(watch);
}

void Exchange::note_received(int64_t n, int64_t total)
{
    if (n > 0)
        note_bytes();
    prog.received   = n;
    prog.to_receive = total;
    prog.status     = out->status;
    out->downloaded = n;
    record_progress(call, prog);
    report_progress();
}

bool Exchange::take(const uint8_t* data, size_t n)
{
    if (n > 0)
        note_bytes();
    if (tee && !tee_over)
    {
        if (tee->size() + n > tee_cap)
        {
            tee_over = true;
            tee->clear();
            tee->shrink_to_fit();
        }
        else
            tee->append((const char*)data, n);
    }
    // A redirect's own body is not what was asked for: it is never written to
    // the app's file or handed to its chunk handler. A little of it is kept in
    // memory in case the redirect turns out to be the end of the line.
    const bool redirecting = req->follow_redirects && out->status >= 300 && out->status < 400 &&
                             out->headers.has("Location");
    // The same goes for a challenge that is about to be answered: the 401's
    // page is not the file, and the chunk handler is not its audience.
    const bool challenged = auth_may_answer && out->status == 401 &&
                            out->headers.has("WWW-Authenticate");
    if (redirecting || challenged)
    {
        if (out->body.size() < kRedirectBodyCap)
            out->body.append((const char*)data, n);
        return true;
    }

    if (to_file)
    {
        if (!open_file())
            return false;
        if (fwrite(data, 1, n, file) != n)
        {
            stopped      = true;
            stop_error   = Error::Io;
            stop_message = "the download could not be written to " + file_path;
            return false;
        }
        return true;
    }

    if (to_chunks && !call)
    {
        // A synchronous send(): inline, on the calling thread, as dil_net.h
        // promises -- there is no frame thread to queue for, and the queue
        // dropped a null Call's chunks, the whole body with them.
        if (n > 0 && req->on_chunk)
        {
            req->on_chunk(data, n);
            chunks_delivered = true;
        }
        return true;
    }
    if (to_chunks)
    {
        if (!wait_for_room(call))
            return false;
        queue_chunk(call, data, n);
        if (n > 0)
            chunks_delivered = true;
        return true;
    }

    out->body.append((const char*)data, n);
    return true;
}

//-- the C hooks the backend is handed ---------------------------------------

size_t tr_pull(void* ctx, uint8_t* buf, size_t cap)
{
    return ((Exchange*)ctx)->give(buf, cap);
}

bool tr_push(void* ctx, const uint8_t* data, size_t n)
{
    return ((Exchange*)ctx)->take(data, n);
}

void tr_sent(void* ctx, int64_t n, int64_t total) { ((Exchange*)ctx)->note_sent(n, total); }

void tr_received(void* ctx, int64_t n, int64_t total)
{
    ((Exchange*)ctx)->note_received(n, total);
}

// A backend that polls this between blocks is told to stop for a cancel and for
// a phase that ran out alike; the core knows which it was by the time perform()
// returns.
bool tr_cancelled(void* ctx)
{
    Exchange* x = (Exchange*)ctx;
    if (x->cancelled())
        return true;
    // A body that could not be read: the backend breaks off instead of ending
    // the body there (a chunked body's last chunk would make it look whole).
    if (x->stopped)
        return true;
    if (x->timed_out.load(std::memory_order_acquire) != 0)
    {
        x->poll_saw_timeout = true;
        return true;
    }
    return false;
}

// The status line and headers are in: the first-byte phase is over.
void tr_answering(void* ctx)
{
    Exchange* x = (Exchange*)ctx;
    if (x->watch)
        g_watch->answering(x->watch);
}

void tr_abortable(void* ctx, void* target, void (*abort)(void*));

// The body again from its first byte, for a backend that must send it twice.
// A file or a string can be; a BodySource the app drained cannot.
bool tr_rewind(void* ctx)
{
    Exchange* x = (Exchange*)ctx;
    if (x->req->body_source && !x->req->body_open)
        return false;
    if (!x->open_body())
        return false;
    x->prog.sent = 0;
    x->out->uploaded = 0;
    return true;
}

// An answer that did not come from the network this time -- the HTTP cache's
// -- handed on exactly as a backend would hand one: the status and headers,
// then the body through take(), so it lands wherever this request's bodies go
// (memory, a file, a chunk handler) with progress on the way.
void deliver_stored(Exchange& x, Response& out, const Response& stored)
{
    out.status      = stored.status;
    out.status_text = stored.status_text;
    out.headers     = stored.headers;
    out.body.clear();

    const std::string& b     = stored.body;
    const int64_t      total = (int64_t)b.size();
    x.note_received(0, total);
    size_t at = 0;
    while (at < b.size())
    {
        const size_t n = b.size() - at < kBlock ? b.size() - at : kBlock;
        if (!x.take((const uint8_t*)b.data() + at, n))
            break;
        at += n;
        x.note_received((int64_t)at, total);
    }
}

} // namespace

//-----------------------------------------------------------------------------
// The call
//-----------------------------------------------------------------------------

namespace detail {

// One request's shared state. Reference-counted: the caller's Handle holds
// one, the pool holds one from the moment it is queued until it is finished,
// and every queued event holds one until the frame thread has delivered it.
struct Call
{
    std::atomic<int> refs{ 0 };
    std::atomic<int> state{ (int)Status::Queued };
    std::atomic<int> cancel{ 0 };

    Request  request;
    Response response;
    Handler  handler;

    // Progress, and whether an event for it is already waiting. The latest
    // value is what the frame thread delivers, so a fast transfer costs one
    // callback a frame rather than one a block.
    std::mutex progress_lock;
    Progress   progress;
    bool       progress_queued = false;

    // What can break this call out of a blocking read, registered by the
    // backend while it has something to break. Held under its own lock so a
    // cancel from the frame thread cannot race the worker putting it down.
    std::mutex abort_lock;
    void*      abort_target = nullptr;
    void (*abort_fn)(void*) = nullptr;

    static Handle handle_for(Call* c)
    {
        c->refs.fetch_add(1, std::memory_order_relaxed);
        return Handle(c);
    }
};

} // namespace detail

namespace {

bool Exchange::cancelled() const
{
    return call && call->cancel.load(std::memory_order_relaxed) != 0;
}

void tr_abortable(void* ctx, void* target, void (*abort)(void*))
{
    Exchange* x = (Exchange*)ctx;

    // An async call keeps its registration on the Call, where Handle::cancel()
    // looks for it; a synchronous send() has no Call and keeps it on the
    // Exchange, where only the watchdog does.
    std::mutex& lock_of = x->call ? x->call->abort_lock : x->abort_lock;
    void*&      slot    = x->call ? x->call->abort_target : x->abort_target;
    void (*&fn)(void*)  = x->call ? x->call->abort_fn : x->abort_fn;

    std::lock_guard<std::mutex> lock(lock_of);
    slot = target;
    fn   = abort;

    // Cancelled -- or timed out -- between the check at the top of the hop and
    // here: nobody had anything to abort when it happened, so do it now, still
    // under the lock, which is where every abort happens.
    const bool already = (x->call && x->call->cancel.load(std::memory_order_relaxed) != 0) ||
                         x->timed_out.load(std::memory_order_acquire) != 0;
    if (target && abort && already)
        abort(target);
}

// The watchdog's thread says a phase ran out. Say so, then break whatever the
// backend is blocked in -- through the same registration a cancel uses, under
// the same lock.
void watch_fire(void* ctx, int phase)
{
    Exchange* x = (Exchange*)ctx;
    x->timed_out.store(phase + 1, std::memory_order_release);

    std::mutex& lock_of = x->call ? x->call->abort_lock : x->abort_lock;
    void*&      slot    = x->call ? x->call->abort_target : x->abort_target;
    void (*&fn)(void*)  = x->call ? x->call->abort_fn : x->abort_fn;

    std::lock_guard<std::mutex> lock(lock_of);
    if (fn && slot)
        fn(slot);
}

void call_ref(Call* c)
{
    if (c)
        c->refs.fetch_add(1, std::memory_order_relaxed);
}

void call_unref(Call* c)
{
    if (c && c->refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
        delete c;
}

void record_progress(Call* c, const Progress& p)
{
    if (!c)
        return;
    std::lock_guard<std::mutex> lock(c->progress_lock);
    c->progress = p;
}

} // namespace

//-----------------------------------------------------------------------------
// The pool, and the queue back to the frame thread
//-----------------------------------------------------------------------------
//
// A handful of worker threads, made as they are needed and given up after a
// while idle, because an app that fetches once at startup should not keep four
// threads for the rest of its life. Everything the pool holds is here, in one
// namespace-scope object: this translation unit only exists at all in an app
// that makes a request, so its one .init_array entry is paid by the apps that
// asked for it.

namespace {

enum class EventKind
{
    Chunk,
    Progress,
    Done
};

struct Event
{
    Call*       call = nullptr;   // holds a reference until it is delivered
    EventKind   kind = EventKind::Done;
    std::string bytes;            // Chunk
};

struct Pool
{
    std::mutex              m;
    std::condition_variable work;      // a worker waits here for a request
    std::condition_variable drained;   // a worker waits here for the frame thread
    std::vector<Call*>      queue;     // waiting, each holding a reference
    std::vector<Event>      events;    // for the frame thread, in order
    size_t                  queued_bytes = 0;
    int                     workers      = 0;
    int                     idle         = 0;
    int                     limit        = 4;
    int                     flight       = 0;   // queued or running
};

// Never destroyed: the workers are detached, and one may still be waiting on `work` when the process exits.
// glibc's pthread_cond_destroy waits for every waiter to leave, so destroying the pool at exit would hang
// the exiting thread forever (Linux; Windows' and bionic's condition variables do not wait).
Pool& g_pool = *new Pool;

// How long a worker waits for another request before giving up its thread.
constexpr int kWorkerIdleMs = 20000;

// How many bytes of a streamed body may be waiting for the frame thread before
// the worker slows down to its speed. A screen that takes its chunks a frame
// at a time cannot be outrun by a fast connection without this.
constexpr size_t kMaxQueuedBytes = 1024 * 1024;

void worker_main();

// The frame thread's end of it: installed with the runtime the first time a
// request is made, so an app that makes none never has the hook.
bool g_hook_installed = false;

void install_pump_hook()
{
    if (g_hook_installed)
        return;
    g_hook_installed = true;
    dil::add_frame_task_hook(&pump);
}

// Every event goes through here: one place that takes the reference, keeps the
// order and wakes an idle app so the frame that delivers it actually happens.
// `adopt` hands the event the caller's own reference instead of taking one.
void queue_event(Call* c, EventKind kind, const uint8_t* data = nullptr, size_t n = 0, bool adopt = false)
{
    {
        std::lock_guard<std::mutex> lock(g_pool.m);
        if (!adopt)
            call_ref(c);
        g_pool.events.push_back(Event{ c, kind, std::string() });
        if (data && n)
        {
            g_pool.events.back().bytes.assign((const char*)data, n);
            g_pool.queued_bytes += n;
        }
    }
    dil::wake_host();
}

void queue_chunk(Call* c, const uint8_t* data, size_t n)
{
    if (c)
        queue_event(c, EventKind::Chunk, data, n);
}

void queue_progress(Call* c)
{
    if (!c)
        return;
    {
        std::lock_guard<std::mutex> lock(c->progress_lock);
        if (c->progress_queued)
            return;   // one is already waiting; it will carry the latest value
        c->progress_queued = true;
    }
    queue_event(c, EventKind::Progress);
}

// The worker's brake: hold here while the frame thread is behind, so a fast
// download cannot fill memory with chunks a screen has not taken yet.
bool wait_for_room(Call* c)
{
    std::unique_lock<std::mutex> lock(g_pool.m);
    while (g_pool.queued_bytes > kMaxQueuedBytes)
    {
        if (c && c->cancel.load(std::memory_order_relaxed))
            return false;
        g_pool.drained.wait_for(lock, std::chrono::milliseconds(100));
    }
    return true;
}

} // namespace

//-----------------------------------------------------------------------------
// One request, hops and all
//-----------------------------------------------------------------------------

namespace detail {

// A name that is an RFC 9110 token, and a value with no control character but
// a tab. Shared with the WebSocket handshake (dil_net_ws.cpp).
bool header_fits(const std::string& name, const std::string& value)
{
    if (name.empty())
        return false;
    for (char c : name)
    {
        const unsigned char u = (unsigned char)c;
        if (u <= 0x20 || u >= 0x7f || strchr("\"(),/:;<=>?@[\\]{}", c))
            return false;
    }
    for (char c : value)
    {
        const unsigned char u = (unsigned char)c;
        if ((u < 0x20 && c != '\t') || u == 0x7f)
            return false;
    }
    return true;
}

// A space and the bytes past ASCII have no place on a request line, and what
// became of them was the backend's: WinHTTP escaped them, curl and NSURL refused
// the URL, and h1 wrote "GET /a b HTTP/1.1". Escaped here for all of them, as a
// browser does -- a Location header with a raw space or UTF-8 name is common.
// Nothing else is touched: what is already %-escaped stays as it was written.
// Shared with the WebSocket handshake (dil_net_ws.cpp).
std::string escape_wire(const std::string& s)
{
    static const char* kHex = "0123456789ABCDEF";
    size_t             n    = 0;
    for (unsigned char c : s)
        n += c == ' ' || c >= 0x80;
    if (!n)
        return s;
    std::string out;
    out.reserve(s.size() + n * 2);
    for (unsigned char c : s)
    {
        if (c == ' ' || c >= 0x80)
        {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0xF];
        }
        else
            out += (char)c;
    }
    return out;
}

bool escape_wire(Url& u)
{
    std::string path = escape_wire(u.path), query = escape_wire(u.query);
    const bool  changed = path != u.path || query != u.query;
    u.path  = std::move(path);
    u.query = std::move(query);
    return changed;
}

} // namespace detail

namespace {

using detail::header_fits;
using detail::escape_wire;

// A header name for a message: its control characters shown as '?'.
std::string printable(const std::string& s)
{
    std::string out = s.substr(0, 60);
    for (char& c : out)
        if ((unsigned char)c < 0x20 || c == 0x7f)
            c = '?';
    return out;
}

// Follow the redirects here rather than in each backend: one rule, one place,
// and a final URL that is true whatever the platform would have done.
void perform_hops(const Request& original, Response& out, Exchange& x)
{
    Url url;
    if (!Url::parse(original.url, url))
    {
        out.error   = Error::BadUrl;
        out.message = "not an absolute URL: " + original.url;
        out.url     = original.url;
        return;
    }
    escape_wire(url);

    // A header that would break the request apart: a line break in a value
    // starts a header of its own (or a second request), a name that is not a
    // token is no header. Refused here, for every backend alike -- Android's
    // own stack throws on them, WinHTTP and curl would have sent them.
    for (const Headers::Entry& e : original.headers)
        if (!header_fits(e.name, e.value))
        {
            out.error   = Error::Unsupported;
            out.message = "the header \"" + printable(e.name) +
                          "\" has a line break or a character no header may carry";
            out.url     = original.url;
            return;
        }

    Request hop = original;
    hop.url     = url.str();

    // `hop` is this function's, and the caller may come back for another
    // attempt after it is gone, so x must never be left pointing at it.
    struct Restore
    {
        Exchange&      x;
        const Request& original;
        ~Restore() { x.req = &original; }
    } restore{ x, original };

    // The Cookie header the request carried itself, if any. Each hop starts
    // from it rather than from the last hop's, or a redirect would send the
    // jar's cookies stacked on top of the previous hop's.
    const std::string* own    = original.headers.find("Cookie");
    const bool         had    = own != nullptr;
    const std::string  carried = had ? *own : std::string();

    // The credentials a request carried itself -- its own Authorization, its
    // own Cookie -- are for the origin it was made to. A redirect elsewhere
    // (another host, another port, or http from https) goes on without them,
    // as a browser's and curl's do, and never gets them back.
    const Url first      = url;
    bool      left_first = false;

    // The two-phase timeout, if the request asked for one. A phase left at 0
    // is the read timeout, and with either set the platform is not given a
    // read timeout of its own: the phases replace it. When the watchdog is not
    // linked the first phase is the best the platform can do.
    const bool phased = original.first_byte_timeout_ms > 0 || original.stall_timeout_ms > 0;
    x.first_ms = original.first_byte_timeout_ms > 0 ? original.first_byte_timeout_ms
                                                     : original.read_timeout_ms;
    x.stall_ms = original.stall_timeout_ms > 0 ? original.stall_timeout_ms
                                                : original.read_timeout_ms;
    if (phased)
        hop.read_timeout_ms = g_watch ? 0 : x.first_ms;

    // Digest / Any. A request with an Authorization of its own is not touched;
    // and only the origin it was made to is ever answered.
    const bool wants_auth = g_auth_pre && g_auth_answer &&
                            original.auth_scheme != AuthScheme::None &&
                            !original.headers.has("Authorization");
    bool auth_added = false;   // what this hop carries is ours, not the caller's
    bool resend     = false;   // this pass repeats the hop, to answer a challenge
    int  auth_tries = 0;

    for (int redirects = 0;;)
    {
        if (url.scheme != "http" && url.scheme != "https")
        {
            out.error   = Error::BadUrl;
            out.message = "no backend for " + url.scheme + "://";
            out.url     = hop.url;
            return;
        }
        if (url.scheme == "http" && !original.tls.allow_cleartext)
        {
            out.error   = Error::Unsupported;
            out.message = "plain http is off for this request; set tls.allow_cleartext for " + url.host;
            out.url     = hop.url;
            return;
        }

        if (x.cancelled())
        {
            out.error   = Error::Cancelled;
            out.message = "cancelled";
            out.url     = hop.url;
            return;
        }

        // The jar's cookies for where this hop is going -- which is not
        // necessarily where the last one went, so it is done per hop, from
        // what the request itself said rather than from the last hop's.
        if (g_cookie_apply && original.use_cookies)
        {
            hop.headers.remove("Cookie");
            if (had && !left_first)
                hop.headers.set("Cookie", carried);
            g_cookie_apply(hop.url, hop.headers, original.cookie_jar.get());
        }

        // A new hop starts without the answer the last one was given -- it may
        // be going somewhere else -- and takes one from what is already known
        // about where it is going. A repeat keeps the answer it was just given.
        bool preauthorized = false;
        if (wants_auth)
        {
            if (!resend)
            {
                if (auth_added)
                    hop.headers.remove("Authorization");
                auth_tries    = 0;
                auth_added    = g_auth_pre(original, hop);
                preauthorized = auth_added;
            }
            else
                preauthorized = false;
        }
        resend            = false;
        x.auth_may_answer = wants_auth && auth_tries < 3;

        const int attempt = out.attempts;

        out             = Response{};
        out.url         = hop.url;
        out.attempts    = attempt;
        x.out           = &out;
        // This hop's, not the original's: a 303 has already turned a POST into
        // a GET with no body, and it is the hop that knows.
        x.req           = &hop;
        x.prog.received = 0;
        x.prog.to_receive = -1;
        x.prog.status   = 0;
        x.recv_first    = -1.0;
        x.recv_last     = -1.0;

        if (!x.open_body())
        {
            out.error   = x.stop_error;
            out.message = x.stop_message;
            return;
        }

        // The HTTP cache, when there is one and this hop is a GET that may use
        // it: an answer to use instead of the network, or the validators that
        // ask the server whether the stored one is still good.
        const bool  cacheable = g_cache && hop.method == Method::Get &&
                                original.cache_mode != CacheMode::NoStore;
        Response    stored;
        bool        served       = false;
        bool        revalidating = false;
        Headers     conditional;
        std::string kept;   // the body, as it passes, for the cache
        x.tee      = nullptr;
        x.tee_over = false;
        if (cacheable)
        {
            switch (g_cache->lookup(hop, stored, conditional))
            {
            case detail::CacheVerdict::Unavailable:
                out.error   = Error::Offline;
                out.message = "not in the cache, and the request said not to use the network (CacheOnly)";
                x.close_body();
                return;
            case detail::CacheVerdict::Fresh:
                served = true;
                break;
            case detail::CacheVerdict::Revalidate:
                revalidating = true;
                for (const Headers::Entry& h : conditional)
                    hop.headers.set(h.name, h.value);
                break;
            case detail::CacheVerdict::Miss:
                break;
            }
            if (!served)
            {
                x.tee     = &kept;
                x.tee_cap = g_cache->max_entry;
            }
        }

        if (served)
        {
            deliver_stored(x, out, stored);
            out.from_cache = true;
            x.close_body();
            if (logging())
                log_line("-> %s, from the cache", hop.url.c_str());
        }
        else
        {
            backend::Transfer t;
            t.ctx       = &x;
            t.pull      = &tr_pull;
            t.length    = -1;
            t.push      = &tr_push;
            t.sent      = &tr_sent;
            t.received  = &tr_received;
            t.cancelled = &tr_cancelled;
            t.abortable = &tr_abortable;
            t.answering = &tr_answering;
            t.rewind    = &tr_rewind;

            if (!hop.upload_from.empty() && x.up)
                t.length = stream_length(x.up);
            else if (hop.body_source)
                t.length = hop.body_length;
            else
                t.length = (int64_t)hop.body.size();

            x.prog.to_send = t.length;
            x.out->uploaded = 0;

            // The clock starts here, with nothing yet said to the server, and
            // stops again before anything it reads from is gone. stop() does
            // not return while the watchdog is inside fire(), which is what
            // lets `x` be destroyed the moment this hop is over.
            x.timed_out.store(0, std::memory_order_release);
            x.poll_saw_timeout = false;
            if (phased && g_watch)
                x.watch = g_watch->start(x.first_ms, x.stall_ms, &x, &watch_fire);

            // Credentials for a proxy that asks, when the request brought
            // none of its own and some were set for its proxy.
            if (g_proxy && hop.proxy_user.empty() && !hop.proxy_system_credentials)
                g_proxy->fill(hop);

            backend::perform(hop, out, t);

            if (g_proxy && out.error == Error::None && out.status == 407)
                g_proxy->refused(hop, out);

            if (x.watch)
            {
                g_watch->stop(x.watch);
                x.watch = nullptr;
            }

            x.close_body();
            {
                // Whatever the backend registered, it is gone now.
                std::lock_guard<std::mutex> lock(x.call ? x.call->abort_lock : x.abort_lock);
                (x.call ? x.call->abort_target : x.abort_target) = nullptr;
                (x.call ? x.call->abort_fn : x.abort_fn)         = nullptr;
            }
            x.tee = nullptr;

            // The validators were the cache's, for this hop only: a redirect
            // onwards goes without them.
            if (revalidating)
                for (const Headers::Entry& h : conditional)
                    hop.headers.remove(h.name);

            if (g_cookie_store && original.use_cookies && out.error == Error::None)
                g_cookie_store(out.url.empty() ? hop.url : out.url, out.headers, original.cookie_jar.get());

            const bool whole = out.error == Error::None && !x.stopped && !x.cancelled() &&
                               x.timed_out.load(std::memory_order_acquire) == 0;
            if (cacheable && whole)
            {
                if (revalidating && out.status == 304)
                {
                    // Still good: the stored answer is the answer, with what
                    // the 304 said folded into it.
                    g_cache->refresh(hop, out, stored);
                    const std::string at = out.url;
                    deliver_stored(x, out, stored);
                    out.url         = at;
                    out.from_cache  = true;
                    out.revalidated = true;
                    if (logging())
                        log_line("-> 304, the cached answer is still good");
                }
                else
                    g_cache->store(hop, out, kept, !x.tee_over);
            }
            if (g_cache && whole && out.status < 400 &&
                (hop.method == Method::Post || hop.method == Method::Put ||
                 hop.method == Method::Patch || hop.method == Method::Delete))
                g_cache->invalidate(hop, out);
        }

        if (x.stopped)
        {
            out.error   = x.stop_error;
            out.message = x.stop_message;
        }
        if (x.cancelled())
        {
            // Whatever the backend made of having its connection closed under
            // it, what happened was a cancel, and that is what it is called.
            out.error   = Error::Cancelled;
            out.message = "cancelled";
        }
        else if (const int phase = x.timed_out.load(std::memory_order_acquire))
        {
            // The watchdog broke the hop off, and whatever the platform made
            // of its connection being closed under it, what happened was a
            // phase running out. A hop that finished whole by the time the
            // clock got there is left as it was.
            if (out.error != Error::None || x.poll_saw_timeout)
            {
                out          = Response{};
                out.url      = hop.url;
                out.attempts = attempt;
                out.error    = Error::Timeout;
                out.message  = phase == 1
                                   ? "no answer within " + std::to_string(x.first_ms) + " ms"
                                   : "the answer stalled for " + std::to_string(x.stall_ms) + " ms";
            }
        }

        // A 401, and credentials to answer it with: repeat the hop once more,
        // carrying the answer. It is not a redirect and does not count as one.
        if (wants_auth && out.error == Error::None && out.status == 401 && auth_tries < 3 &&
            g_auth_answer(original, hop, out, preauthorized, auth_tries))
        {
            ++auth_tries;
            auth_added = true;
            resend     = true;
            if (logging())
                log_line("-> 401, answering the challenge (%d)", auth_tries);
            continue;
        }

        const bool is_redirect = out.error == Error::None &&
                                 (out.status == 301 || out.status == 302 || out.status == 303 ||
                                  out.status == 307 || out.status == 308);
        if (!is_redirect || !original.follow_redirects)
            break;

        const std::string* location = out.headers.find("Location");
        if (!location || location->empty())
            break;   // a 3xx with nowhere to go is just a 3xx

        if (redirects >= original.max_redirects)
        {
            const std::string last = out.url;
            out                    = Response{};
            out.url                = last;
            out.attempts           = attempt;
            out.error              = Error::TooManyRedirects;
            out.message            = "more than " + std::to_string(original.max_redirects) +
                          " redirects starting at " + original.url;
            break;
        }

        // 307 and 308 send the body again. One the app streamed from a
        // callback (a Multipart among them) has been read and cannot be: the
        // 3xx is the answer then, as a 401 to such a request is.
        if ((out.status == 307 || out.status == 308) && hop.body_source && !hop.body_open)
        {
            out.message = "not followed: a " + std::to_string(out.status) +
                          " redirect needs the body again, and a streamed body cannot be sent twice";
            if (logging())
                log_line("-> %d, %s", out.status, out.message.c_str());
            break;
        }

        Url next;
        if (!Url::resolve(url, *location, next))
        {
            out.error   = Error::BadUrl;
            out.message = "a redirect to something that is not a URL: " + *location;
            break;
        }

        escape_wire(next);
        url     = next;
        hop.url = url.str();

        if (!left_first && (url.scheme != first.scheme || url.host != first.host ||
                            url.effective_port() != first.effective_port()))
        {
            left_first = true;
            if (original.headers.has("Authorization"))
                hop.headers.remove("Authorization");
            if (had)
                hop.headers.remove("Cookie");
            if (logging())
                log_line("-> leaving %s: the request's own credentials stay behind",
                         first.origin().c_str());
        }

        // What every browser does, and what servers are written for: 303, and
        // 301/302 after a POST, continue as a GET with no body. 307 and 308
        // keep the method and the body, which is what they are for.
        // A HEAD stays a HEAD, as it does in a browser and in curl.
        if ((out.status == 303 && hop.method != Method::Head) ||
            ((out.status == 301 || out.status == 302) && hop.method == Method::Post))
        {
            hop.method = Method::Get;
            hop.body.clear();
            hop.upload_from.clear();
            hop.body_source = BodySource();
            hop.body_open   = nullptr;
            hop.headers.remove("Content-Type");
            hop.headers.remove("Content-Length");
        }

        if (logging())
            log_line("-> %d %s, following to %s", out.status, out.status_text.c_str(),
                     hop.url.c_str());

        ++redirects;
    }
}

//-- retrying -----------------------------------------------------------------

bool worth_retrying(const Request& r, const Response& out)
{
    if (out.error == Error::Cancelled)
        return false;
    if (r.retry.idempotent_only && !method_is_idempotent(r.method))
        return false;
    // A body pulled from a callback cannot be asked for twice: the app's
    // source has already been drained and DIL cannot rewind it. A file can,
    // and so can a body that can be opened again (body_open).
    if (r.body_source && !r.body_open)
        return false;

    switch (out.error)
    {
    case Error::Connect:
    case Error::Timeout:
    case Error::Io:
    case Error::Offline:
        return true;
    case Error::None:
        break;
    default:
        return false;
    }

    // The statuses a server uses to say "not now".
    return out.status == 408 || out.status == 425 || out.status == 429 || out.status == 502 ||
           out.status == 503 || out.status == 504;
}

// Retry-After, when it is a count of seconds. The date form exists and is rare;
// a backoff is used for it instead of a date parser nothing else would want.
int retry_after_ms(const Response& out)
{
    const std::string* v = out.headers.find("Retry-After");
    if (!v || v->empty())
        return -1;
    int  seconds = 0;
    bool digits  = false;
    for (char c : *v)
    {
        if (c == ' ')
            continue;
        if (c < '0' || c > '9')
            return -1;
        digits  = true;
        seconds = seconds * 10 + (c - '0');
        if (seconds > 3600)
            return 3600 * 1000;
    }
    return digits ? seconds * 1000 : -1;
}

unsigned next_random()
{
    static std::atomic<unsigned> seed{ 0x9e3779b9u };
    unsigned                     s = seed.load(std::memory_order_relaxed);
    if (s == 0x9e3779b9u)
        s ^= (unsigned)(uint64_t)now_ms();
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    seed.store(s, std::memory_order_relaxed);
    return s;
}

// Waits, unless the request is cancelled while it is waiting.
bool backoff_sleep(int ms, Exchange& x)
{
    const double until = now_ms() + ms;
    while (now_ms() < until)
    {
        if (x.cancelled())
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

void perform_request(const Request& given, Response& out, Call* call)
{
    const double started = now_ms();

    // Credentials written into the proxy string go into their own fields
    // before anything else sees the request -- on a copy, and only for a
    // request that has any, since copying one copies its body.
    Request    split;
    const bool has_split = given.proxy.find('@') != std::string::npos;
    if (has_split)
    {
        split = given;
        split_proxy_credentials(split);
    }
    const Request& r = has_split ? split : given;

    Exchange x;
    x.req       = &r;
    x.out       = &out;
    x.call      = call;
    x.to_chunks = (bool)r.on_chunk;
    x.to_file   = !r.download_to.empty();

    const bool log = logging();
    if (log)
        log_line("-> %s %s%s", method_name(r.method), r.url.c_str(),
                 (r.body.empty() && r.upload_from.empty() && !r.body_source) ? ""
                                                                            : " (with a body)");

    for (int attempt = 1;; ++attempt)
    {
        out.attempts    = attempt;
        x.prog.attempt  = attempt;
        perform_hops(r, out, x);
        out.attempts    = attempt;

        if (attempt > r.retry.attempts || !worth_retrying(r, out))
            break;
        if (x.chunks_delivered)
        {
            // Pieces of the body already reached on_chunk, and they cannot be
            // taken back the way a partial file can: a retry would hand the
            // app the body again from its start.
            if (log)
                log_line("-> %s, not retried: part of the body already reached on_chunk",
                         out.summary().c_str());
            break;
        }

        int wait = retry_after_ms(out);
        if (wait < 0 || !r.retry.respect_retry_after)
        {
            double ms = r.retry.initial_backoff_ms;
            for (int i = 1; i < attempt; ++i)
                ms *= r.retry.multiplier;
            if (ms > r.retry.max_backoff_ms)
                ms = r.retry.max_backoff_ms;
            if (r.retry.jitter && ms > 0)
                ms = ms * 0.5 + (double)(next_random() % 1000) / 1000.0 * (ms * 0.5);
            wait = (int)ms;
        }

        if (log)
            log_line("-> %s, trying again in %d ms (attempt %d of %d)", out.summary().c_str(), wait,
                     attempt + 1, r.retry.attempts + 1);

        if (!backoff_sleep(wait, x))
        {
            out          = Response{};
            out.url      = r.url;
            out.attempts = attempt;
            out.error    = Error::Cancelled;
            out.message  = "cancelled";
            break;
        }
        x.reset_counts();
        x.stopped      = false;
        x.stop_error   = Error::None;
        x.stop_message.clear();
    }

    x.close_body();
    x.finish_file(out.ok());
    out.elapsed_ms   = now_ms() - started;
    out.receiving_ms = x.recv_first >= 0.0 ? x.recv_last - x.recv_first : 0.0;

    if (log)
    {
        if (out.failed())
            log_line("<- %s: %s (%s, %.0f ms)", error_name(out.error), out.message.c_str(),
                     out.url.c_str(), out.elapsed_ms);
        else
            log_line("<- %d %s, %lld bytes (%s, %.0f ms%s)", out.status, out.status_text.c_str(),
                     (long long)(out.downloaded ? out.downloaded : (int64_t)out.body.size()),
                     out.url.c_str(), out.elapsed_ms,
                     out.attempts > 1 ? ", after trying again" : "");
    }
}

} // namespace

Response send(const Request& r)
{
    Response out;
    perform_request(r, out, nullptr);
    // The same hook the pool runs, in the same place in the story: after the
    // answer, before the caller sees it. There is no worker here, so it runs
    // on whoever called -- which is where the rest of this request ran too.
    if (r.on_worker)
        r.on_worker(out);
    return out;
}

//-----------------------------------------------------------------------------
// The pool's workers
//-----------------------------------------------------------------------------

namespace {

void enqueue(Call* c)
{
    install_pump_hook();

    bool spawn = false;
    {
        std::lock_guard<std::mutex> lock(g_pool.m);
        call_ref(c);   // the pool's own reference, until it is finished
        g_pool.queue.push_back(c);
        ++g_pool.flight;
        // More waiting than there are idle workers to take them -- counted
        // against the queue, not `idle == 0`: two sends in a row both see the
        // one idle worker before it wakes, and the second would otherwise wait
        // for the first to finish.
        spawn = g_pool.queue.size() > (size_t)g_pool.idle && g_pool.workers < g_pool.limit;
        if (spawn)
            ++g_pool.workers;
    }
    g_pool.work.notify_one();
    if (spawn)
        std::thread(&worker_main).detach();
}

// Everything that has to happen once, whoever noticed the call was over: the
// worker that finished it, or the frame thread taking one out of the queue.
// The Done event takes over the caller's reference, so the caller must not touch
// the call afterwards: the last reference is then always pump()'s (or a Handle's),
// never a worker's, and the handler the app gave us -- with whatever it captured --
// is destroyed on the app's thread rather than on a worker that lost a race with
// the frame.
void finish(Call* c)
{
    // Before the queue, not after: anything pump() can reach has to be
    // Finished already, or a handler could run while the handle it was given
    // still said Running and response() still gave back nothing.
    c->state.store((int)Status::Finished, std::memory_order_release);
    queue_event(c, EventKind::Done, nullptr, 0, true);
}

void worker_main()
{
    for (;;)
    {
        Call* c = nullptr;
        {
            std::unique_lock<std::mutex> lock(g_pool.m);
            if (g_pool.queue.empty())
            {
                ++g_pool.idle;
                g_pool.work.wait_for(lock, std::chrono::milliseconds(kWorkerIdleMs),
                                     [] { return !g_pool.queue.empty(); });
                --g_pool.idle;
                if (g_pool.queue.empty())
                {
                    --g_pool.workers;   // idle too long; give the thread back
                    return;
                }
            }
            // More threads than the limit allows (set_max_workers() lowered it while they idled): this one goes,
            // and the request waits for a worker within the limit, as the limit says it must.
            if (g_pool.workers > g_pool.limit)
            {
                --g_pool.workers;
                // This thread took the wake-up the request came with: pass it
                // on, or the request waited for another worker's idle timeout
                // (20 s) before anyone looked at it.
                g_pool.work.notify_one();
                return;
            }
            c = g_pool.queue.front();
            g_pool.queue.erase(g_pool.queue.begin());
        }

        c->state.store((int)Status::Running, std::memory_order_release);
        perform_request(c->request, c->response, c);

        // Between the answer landing and the completion being queued: the one
        // place a layer above can work over the bytes without spending a
        // frame on it. Before finish(), so that a handle which says Finished
        // names a response that has already been through it.
        if (c->request.on_worker)
            c->request.on_worker(c->response);

        finish(c);   // the pool's reference goes with it

        {
            std::lock_guard<std::mutex> lock(g_pool.m);
            --g_pool.flight;
        }
    }
}

} // namespace

//-----------------------------------------------------------------------------
// Handle
//-----------------------------------------------------------------------------

Handle::Handle(const Handle& other)
    : call_(other.call_)
{
    call_ref(call_);
}

Handle::~Handle() { call_unref(call_); }

Handle& Handle::operator=(const Handle& other)
{
    if (this != &other)
    {
        call_ref(other.call_);
        call_unref(call_);
        call_ = other.call_;
    }
    return *this;
}

Handle& Handle::operator=(Handle&& other) noexcept
{
    if (this != &other)
    {
        call_unref(call_);
        call_       = other.call_;
        other.call_ = nullptr;
    }
    return *this;
}

Status Handle::status() const
{
    if (!call_)
        return Status::Idle;
    return (Status)call_->state.load(std::memory_order_acquire);
}

const Response& Handle::response() const
{
    // One empty response, for a handle that has nothing to show yet. Shared
    // and never written; a caller that keeps a reference to it past finished()
    // gets the same empty thing, which is the honest answer.
    static const Response kNothing;
    if (!call_ || call_->state.load(std::memory_order_acquire) != (int)Status::Finished)
        return kNothing;
    return call_->response;
}

Progress Handle::progress() const
{
    if (!call_)
        return Progress{};
    std::lock_guard<std::mutex> lock(call_->progress_lock);
    return call_->progress;
}

bool Handle::cancelling() const
{
    return call_ && call_->cancel.load(std::memory_order_relaxed) != 0;
}

void Handle::cancel()
{
    Call* c = call_;
    if (!c)
        return;
    if (c->cancel.exchange(1, std::memory_order_acq_rel) != 0)
        return;   // asked for already

    // Still waiting for a worker: take it out of the queue, and it is over.
    bool taken = false;
    {
        std::lock_guard<std::mutex> lock(g_pool.m);
        for (size_t i = 0; i < g_pool.queue.size(); ++i)
        {
            if (g_pool.queue[i] != c)
                continue;
            g_pool.queue.erase(g_pool.queue.begin() + (long)i);
            --g_pool.flight;
            taken = true;
            break;
        }
    }
    if (taken)
    {
        c->response          = Response{};
        c->response.url      = c->request.url;
        c->response.error    = Error::Cancelled;
        c->response.message  = "cancelled before it was sent";
        finish(c);   // the pool's reference, which the queue held, goes with it
        return;
    }

    // On the wire: break whatever the backend registered. Under the same lock
    // the backend registers with, so it cannot be aborted after it is gone.
    std::lock_guard<std::mutex> lock(c->abort_lock);
    if (c->abort_fn && c->abort_target)
        c->abort_fn(c->abort_target);
}

//-----------------------------------------------------------------------------
// Making requests
//-----------------------------------------------------------------------------

Handle send(const Request& r, Handler on_done)
{
    Call* c    = new Call();
    c->request = r;
    c->handler = std::move(on_done);
    c->refs.store(0, std::memory_order_relaxed);

    Handle h = Call::handle_for(c);   // the caller's reference
    enqueue(c);                       // and the pool's
    return h;
}

Handle get(const std::string& url, Handler on_done)
{
    return send(Request(Method::Get, url), std::move(on_done));
}

Handle get(const std::string& url, const Headers& h, Handler on_done)
{
    Request r(Method::Get, url);
    r.headers = h;
    return send(r, std::move(on_done));
}

Handle head(const std::string& url, Handler on_done)
{
    return send(Request(Method::Head, url), std::move(on_done));
}

Handle del(const std::string& url, Handler on_done)
{
    return send(Request(Method::Delete, url), std::move(on_done));
}

namespace {

Handle with_body(Method m, const std::string& url, std::string body,
                 const std::string& content_type, Handler on_done)
{
    Request r(m, url);
    r.content(std::move(body), content_type);
    return send(r, std::move(on_done));
}

} // namespace

Handle post(const std::string& url, std::string body, const std::string& content_type,
            Handler on_done)
{
    return with_body(Method::Post, url, std::move(body), content_type, std::move(on_done));
}

Handle put(const std::string& url, std::string body, const std::string& content_type,
           Handler on_done)
{
    return with_body(Method::Put, url, std::move(body), content_type, std::move(on_done));
}

Handle patch(const std::string& url, std::string body, const std::string& content_type,
             Handler on_done)
{
    return with_body(Method::Patch, url, std::move(body), content_type, std::move(on_done));
}

Handle download(const std::string& url, const std::string& path, Handler on_done,
                ProgressHandler on_progress)
{
    Request r(Method::Get, url);
    r.download_to  = path;
    r.on_progress  = std::move(on_progress);
    return send(r, std::move(on_done));
}

Handle upload(const std::string& url, const std::string& path, const std::string& content_type,
              Handler on_done, ProgressHandler on_progress)
{
    Request r(Method::Post, url);
    r.upload_from = path;
    r.on_progress = std::move(on_progress);
    r.headers.set("Content-Type", content_type);
    return send(r, std::move(on_done));
}

//-----------------------------------------------------------------------------
// The frame thread's end
//-----------------------------------------------------------------------------

void pump()
{
    for (;;)
    {
        std::vector<Event> batch;
        size_t             freed = 0;
        {
            std::lock_guard<std::mutex> lock(g_pool.m);
            if (g_pool.events.empty())
                return;
            batch.swap(g_pool.events);
            freed               = g_pool.queued_bytes;
            g_pool.queued_bytes = 0;
        }
        if (freed)
            g_pool.drained.notify_all();   // a worker may be waiting for room

        // Outside the lock: a handler may start another request, and it would
        // deadlock on the pool if it did so while holding it. The loop goes
        // round again in case it also finished one.
        for (Event& e : batch)
        {
            Call* c = e.call;
            switch (e.kind)
            {
            case EventKind::Chunk:
                if (c->request.on_chunk && !e.bytes.empty())
                    c->request.on_chunk((const uint8_t*)e.bytes.data(), e.bytes.size());
                break;

            case EventKind::Progress:
            {
                Progress p;
                {
                    std::lock_guard<std::mutex> lock(c->progress_lock);
                    p                  = c->progress;
                    c->progress_queued = false;
                }
                if (c->request.on_progress)
                    c->request.on_progress(p);
                break;
            }

            case EventKind::Done:
                if (c->handler)
                    c->handler(c->response);
                break;
            }
            call_unref(c);   // this event's reference
        }
    }
}

int in_flight()
{
    std::lock_guard<std::mutex> lock(g_pool.m);
    return g_pool.flight;
}

void set_max_workers(int n)
{
    std::lock_guard<std::mutex> lock(g_pool.m);
    g_pool.limit = n < 1 ? 1 : n;
}

int max_workers()
{
    std::lock_guard<std::mutex> lock(g_pool.m);
    return g_pool.limit;
}

} // namespace net
} // namespace dil
