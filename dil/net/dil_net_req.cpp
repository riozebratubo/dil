// dil::net::req -- the runtime a compiled .req leans on.
//
// The descriptor types are static const data the generated code fills in; what
// is here is everything that reads them: the values a caller sets, the
// interpolation, the join from a descriptor to a dil::net::Request, the fold
// from a dil::net::Response to an Outcome, and the two ways of sending.
//
// Nothing here speaks HTTP and nothing here parses a .req: the file was read
// at build time and what reached the device is a table.
//
// The string-keyed make_request() is NOT here -- it is dil_net_req_map.cpp, a
// translation unit of its own, so an app that only uses the generated classes
// links none of it.
//
// Nothing here throws.

#include "dil/net/dil_net_req.h"

#include "dil/runtime/dil.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

#if defined(_WIN32)
#include <direct.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <utility>

namespace dil {
namespace net {
namespace req {

//-----------------------------------------------------------------------------
// Names
//-----------------------------------------------------------------------------

const char* field_type_name(FieldType t)
{
    switch (t)
    {
    case FieldType::String:     return "string";
    case FieldType::Int:        return "int";
    case FieldType::Real:       return "real";
    case FieldType::Bool:       return "bool";
    case FieldType::StringList: return "list<string>";
    case FieldType::File:       return "file";
    }
    return "?";
}

const char* body_kind_name(BodyKind k)
{
    switch (k)
    {
    case BodyKind::Form:      return "form";
    case BodyKind::Json:      return "json";
    case BodyKind::Multipart: return "multipart";
    case BodyKind::Raw:       return "raw";
    case BodyKind::File:      return "file";
    }
    return "?";
}

const char* failure_name(Failure f)
{
    switch (f)
    {
    case Failure::None:             return "none";
    case Failure::BadUrl:           return "bad url";
    case Failure::Offline:          return "offline";
    case Failure::Resolve:          return "resolve";
    case Failure::Connect:          return "connect";
    case Failure::Timeout:          return "timeout";
    case Failure::Tls:              return "tls";
    case Failure::Io:               return "io";
    case Failure::TooManyRedirects: return "too many redirects";
    case Failure::Cancelled:        return "cancelled";
    case Failure::Unsupported:      return "unsupported";
    case Failure::Internal:         return "internal";
    case Failure::HttpStatus:       return "http status";
    case Failure::MissingField:     return "missing field";
    case Failure::UnknownField:     return "unknown field";
    case Failure::BadField:         return "bad field";
    case Failure::BadJson:          return "bad json";
    case Failure::MissingMember:    return "missing member";
    case Failure::BadMember:        return "bad member";
    case Failure::FileWrite:        return "file write";
    case Failure::NotSendable:      return "not sendable";
    case Failure::BadTemplate:      return "bad template";
    }
    return "?";
}

Failure failure_of(Error e)
{
    switch (e)
    {
    case Error::None:             return Failure::None;
    case Error::BadUrl:           return Failure::BadUrl;
    case Error::Offline:          return Failure::Offline;
    case Error::Resolve:          return Failure::Resolve;
    case Error::Connect:          return Failure::Connect;
    case Error::Timeout:          return Failure::Timeout;
    case Error::Tls:              return Failure::Tls;
    case Error::Io:               return Failure::Io;
    case Error::TooManyRedirects: return Failure::TooManyRedirects;
    case Error::Cancelled:        return Failure::Cancelled;
    case Error::Unsupported:      return Failure::Unsupported;
    case Error::Internal:         return Failure::Internal;
    }
    return Failure::Internal;
}

//-----------------------------------------------------------------------------
// Logging
//-----------------------------------------------------------------------------

namespace {

bool g_logging = false;

// Read on the thread that logs and written from the frame thread; a pointer,
// so a log line racing a change sees the old sink or the new one.
std::atomic<LogSink> g_sink{ nullptr };

// debug.dil.req / DIL_REQ_LOG, read once a request as the transport's is.
bool switched_on()
{
#if defined(__ANDROID__)
    char v[PROP_VALUE_MAX] = {};
    __system_property_get("debug.dil.req", v);
#else
    const char* v = getenv("DIL_REQ_LOG");
#endif
    return v && v[0] && v[0] != '0';
}

void log_line(const char* fmt, ...)
{
    char    buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    backend::log(buf);
    if (const LogSink sink = g_sink.load(std::memory_order_acquire))
        sink(buf);
}

} // namespace

void set_logging(bool on) { g_logging = on; }

void set_log_sink(LogSink sink) { g_sink.store(sink, std::memory_order_release); }

// debug.dil.net turning the transport's log on turns this one on with it: two
// switches for one request is one too many, and the lines interleave into a
// story of the same send.
bool logging()
{
    return g_logging || switched_on() || g_sink.load(std::memory_order_relaxed) || ::dil::net::logging();
}

//-----------------------------------------------------------------------------
// Outcome
//-----------------------------------------------------------------------------

std::string Outcome::summary() const
{
    char buf[64];

    if (failure == Failure::None)
    {
        snprintf(buf, sizeof(buf), "%d, %lld bytes in %lld ms", status, (long long)received,
                 (long long)total_ms);
        std::string s = buf;
        if (attempts > 1)
            s += ", after trying again";
        return s;
    }

    std::string s = failure_name(failure);
    if (failure == Failure::HttpStatus)
    {
        snprintf(buf, sizeof(buf), " %d", status);
        s += buf;
    }
    if (!message.empty())
    {
        s += ": ";
        s += message;
    }
    return s;
}

//-----------------------------------------------------------------------------
// The values a caller sets
//-----------------------------------------------------------------------------

Bag::Bag(const RequestDesc* d)
    : desc_(d)
    , slots_(d ? d->field_count : 0)
{
}

void Bag::put(uint16_t i, std::string v)
{
    if (i < slots_.size())
    {
        slots_[i].text = std::move(v);
        slots_[i].set  = true;
    }
}

void Bag::put_list(uint16_t i, std::vector<std::string> v)
{
    if (i < slots_.size())
    {
        slots_[i].list = std::move(v);
        slots_[i].set  = true;
    }
}

int Bag::index_of(const std::string& name) const
{
    if (!desc_ || desc_->field_count == 0)
        return -1;

    // The table is sorted by name, so this is a binary search and not a map.
    size_t lo = 0, hi = desc_->field_count;
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        const int    cmp = strcmp(desc_->fields[mid].name, name.c_str());
        if (cmp == 0)
            return (int)mid;
        if (cmp < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return -1;
}

bool Bag::is_set(uint16_t i) const
{
    return i < slots_.size() && slots_[i].set;
}

// At namespace scope, made before main: a function's own static is set up on
// first use with no lock (DIL builds with /Zc:threadSafeInit- and
// -fno-threadsafe-statics), and a Bag is read on the request's worker.
const std::string              kNoText;
const std::vector<std::string> kNoList;

const std::string& Bag::text(uint16_t i) const
{
    return i < slots_.size() ? slots_[i].text : kNoText;
}

const std::vector<std::string>& Bag::list(uint16_t i) const
{
    return i < slots_.size() ? slots_[i].list : kNoList;
}

std::string Bag::effective(uint16_t i, bool& have) const
{
    have = false;
    if (i >= slots_.size() || !desc_)
        return std::string();
    if (slots_[i].set)
    {
        have = true;
        return slots_[i].text;
    }
    if (desc_->fields[i].def)
    {
        have = true;
        return desc_->fields[i].def;
    }
    return std::string();
}

namespace {

// A real as text, wherever one becomes a field's value. %.17g round-trips a
// double exactly, which a value the app computed and a server compares had
// better do. NaN and the infinities have no number to round-trip, so they are
// spelled the way JS String() spells them -- one spelling however the value
// arrived, and the one a `body json` recognises to write null for (dilc
// review pass 2, 2026-10-18).
std::string real_text(double v)
{
    if (isnan(v))
        return "NaN";
    if (isinf(v))
        return v < 0 ? "-Infinity" : "Infinity";
    // The shortest of %.15g / %.16g / %.17g that reads back as the same
    // double: 0.1 goes on the wire as "0.1", not "0.10000000000000001"
    // (dilc review 2026-10-19).
    char buf[40];
    for (int prec = 15; prec <= 17; ++prec)
    {
        snprintf(buf, sizeof(buf), "%.*g", prec, v);
        if (prec == 17 || strtod(buf, nullptr) == v)
            break;
    }
    return buf;
}

// A string from the map API, checked against what the field was declared to
// be. The typed path never comes through here: its setters take the C++ type.
bool parse_as(FieldType t, const std::string& in, std::string& out, std::string& why)
{
    switch (t)
    {
    case FieldType::String:
    case FieldType::StringList:
    case FieldType::File:       // a path, and a path is a string
        out = in;
        return true;

    case FieldType::Int:
    {
        // Digits, with a '-' or '+' in front at most: strtoll alone would
        // also take leading space, and clamp a number too big for 64 bits
        // to the largest one without a word.
        const size_t first = !in.empty() && (in[0] == '-' || in[0] == '+') ? 1 : 0;
        if (first >= in.size() || in.find_first_not_of("0123456789", first) != std::string::npos)
        {
            why = "\"" + in + "\" is not a whole number";
            return false;
        }
        errno             = 0;
        const long long v = strtoll(in.c_str(), nullptr, 10);
        if (errno == ERANGE)
        {
            why = "\"" + in + "\" does not fit in 64 bits";
            return false;
        }
        char buf[32];
        snprintf(buf, sizeof(buf), "%lld", v);
        out = buf;
        return true;
    }

    case FieldType::Real:
    {
        char*        end = nullptr;
        const double v   = strtod(in.c_str(), &end);
        // strtod skips leading space; the field's text is the number alone.
        if (end == in.c_str() || *end != '\0' || isspace((unsigned char)in[0]))
        {
            why = "\"" + in + "\" is not a number";
            return false;
        }
        out = real_text(v);
        return true;
    }

    case FieldType::Bool:
        if (in == "true" || in == "1")  { out = "true";  return true; }
        if (in == "false" || in == "0") { out = "false"; return true; }
        why = "\"" + in + "\" is not true or false";
        return false;
    }
    out = in;
    return true;
}

} // namespace

bool Bag::put_text(const std::string& name, const std::string& value, bool header, Failure& why,
                   std::string& message)
{
    const int at = index_of(name);
    if (at < 0)
    {
        why     = Failure::UnknownField;
        message = "\"" + name + "\" is not declared";
        return false;
    }

    const FieldDesc& f = desc_->fields[at];

    // Which map it arrived in has to match where the declaration puts it:
    // setting a query parameter as a header would silently go somewhere else.
    const bool is_header = f.place == Place::Header;
    if (is_header != header)
    {
        why     = Failure::UnknownField;
        message = "\"" + name + "\" is declared as a " + (is_header ? "header" : "param") +
                  ", not as a " + (header ? "header" : "param");
        return false;
    }

    std::string parsed, bad;
    if (!parse_as(f.type, value, parsed, bad))
    {
        why     = Failure::BadField;
        message = "\"" + name + "\" is " + field_type_name(f.type) + ": " + bad;
        return false;
    }

    // A list set through the map API takes one value; set it again for
    // another, which is what a repeated query parameter looks like anyway.
    if (f.type == FieldType::StringList)
    {
        std::vector<std::string> l = slots_[at].set ? slots_[at].list : std::vector<std::string>();
        l.push_back(parsed);
        put_list((uint16_t)at, std::move(l));
    }
    else
        put((uint16_t)at, std::move(parsed));

    return true;
}

//-----------------------------------------------------------------------------
// Where {cache}, {files} and {external} point
//-----------------------------------------------------------------------------

// Asked of the platform once, the first time a template names one of them --
// dil_net_req_dirs.cpp, which is reached from here and nowhere else, so an app
// with no .req links no platform-directory code.
namespace detail {
bool platform_dirs(Dirs& out);
}

namespace {

struct DirState
{
    Dirs d;
    bool asked = false;
};

// Namespace scope: -fno-threadsafe-statics, and a request may be built on any
// thread -- send_blocking() on a worker while the frame thread sends too -- so
// the first ask, and set_dirs(), go under the lock.
DirState   g_dirs;
std::mutex g_dirs_m;

DirState& the_dirs() { return g_dirs; }

} // namespace

void set_dirs(const Dirs& d)
{
    std::lock_guard<std::mutex> hold(g_dirs_m);
    DirState&                   s = the_dirs();
    s.d     = d;
    s.asked = true;   // what the host says beats what the platform would have
}

const Dirs& dirs()
{
    std::lock_guard<std::mutex> hold(g_dirs_m);
    DirState&                   s = the_dirs();
    if (!s.asked)
    {
        s.asked = true;
        detail::platform_dirs(s.d);
    }
    return s.d;
}

//-----------------------------------------------------------------------------
// Interpolation
//-----------------------------------------------------------------------------

namespace {

int64_t epoch_ms()
{
    using clock = std::chrono::system_clock;
    return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
               clock::now().time_since_epoch())
        .count();
}

// Everything a path separator or a control character would do to a filename,
// undone. Used by a file result's name; a value never adds a directory.
std::string for_filename(const std::string& in)
{
    std::string out;
    out.reserve(in.size());
    for (char c : in)
    {
        const unsigned char u = (unsigned char)c;
        if (u < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
            c == '<' || c == '>' || c == '|')
            out += '_';
        else
            out += c;
    }
    return out;
}

// A path segment that a bound value made "." or ".." -- by itself, with a
// neighbour, or with the template's own dots -- would step out of the
// directory the template named: separators alone are not enough. The value's
// dots in such a segment become '_'. Dots the template wrote stay, and so does
// a builtin directory, which is no value.
void no_dot_segments(std::string& out, const std::vector<std::pair<size_t, size_t>>& values)
{
    size_t begin = 0;
    for (size_t i = 0; i <= out.size(); ++i)
    {
        if (i < out.size() && out[i] != '/' && out[i] != '\\')
            continue;
        const size_t n = i - begin;
        if ((n == 1 && out[begin] == '.') || (n == 2 && out[begin] == '.' && out[begin + 1] == '.'))
            for (const auto& v : values)
                for (size_t k = std::max(v.first, begin); k < std::min(v.second, i); ++k)
                    out[k] = '_';
        begin = i + 1;
    }
}

std::string encoded(const std::string& v, Encode enc)
{
    switch (enc)
    {
    case Encode::Url:  return percent_encode(v);
    case Encode::File: return for_filename(v);
    case Encode::Raw:  break;
    }
    return v;
}

// The worker behind interpolate(). `expand` says whether a {hole} that falls
// back to its field's declared default interpolates that default -- true at
// the top, false one level down, so every read of a default gets exactly one
// level and a default that names itself resolves to its own text instead of
// looping (dilc review pass 2, 2026-10-18).
bool interp(const RequestDesc& d, const Bag& b, const char* tmpl, Encode enc, bool expand,
            std::string& out, Failure& why, std::string& message)
{
    out.clear();
    if (!tmpl)
        return true;

    // Where each bound value landed in `out`, for no_dot_segments().
    std::vector<std::pair<size_t, size_t>> values;

    for (const char* p = tmpl; *p;)
    {
        if (p[0] == '{' && p[1] == '{') { out += '{'; p += 2; continue; }
        if (p[0] == '}' && p[1] == '}') { out += '}'; p += 2; continue; }
        if (*p != '{')                  { out += *p++;        continue; }

        const char* close = strchr(p, '}');
        if (!close)
        {
            why     = Failure::BadTemplate;
            message = std::string("unclosed { in \"") + tmpl + "\"";
            return false;
        }

        const std::string name(p + 1, close - p - 1);
        p = close + 1;

        // The builtins first: a field may not take one of these names, which
        // dilc checks, so there is nothing to resolve between them.
        if (name == "id")
        {
            out += encoded(d.id ? d.id : "", enc);
            continue;
        }
        if (name == "now")
        {
            char buf[32];
            snprintf(buf, sizeof(buf), "%lld", (long long)epoch_ms());
            out += buf;
            continue;
        }
        if (name == "cache" || name == "files" || name == "external")
        {
            const Dirs&        dd  = dirs();
            const std::string& dir = name == "cache" ? dd.cache
                                   : name == "files" ? dd.files
                                                     : dd.external;
            if (dir.empty())
            {
                why     = Failure::BadTemplate;
                message = "{" + name + "} has no directory: the platform did not name one, "
                          "and dil::net::req::set_dirs() was not called";
                return false;
            }
            out += dir;   // a directory is never escaped: it is not a value
            continue;
        }

        const int at = b.index_of(name);
        if (at < 0)
        {
            why     = Failure::BadTemplate;
            message = "{" + name + "} is neither a field of " + (d.name ? d.name : "?") +
                      " nor a builtin";
            return false;
        }

        const FieldDesc& f = d.fields[at];
        if (f.type == FieldType::StringList)
        {
            // A list has no single value to put in the middle of a url, and
            // dilc refuses one there; this is the belt to that braces.
            why     = Failure::BadTemplate;
            message = "{" + name + "} is a list<string> and has no single value";
            return false;
        }

        // What was set, or the declared default. A value the caller set is
        // used exactly as it was set; a default is a template the block wrote,
        // so it interpolates -- one level, as `expand` explains above.
        bool        have = false;
        std::string v    = b.effective((uint16_t)at, have);
        if (!have)
        {
            if (f.omit)
                continue;   // `: null` -- it simply is not there
            why     = Failure::MissingField;
            message = "\"" + name + "\" was never set";
            return false;
        }
        if (expand && !b.is_set((uint16_t)at) && f.def)
        {
            std::string expanded;
            if (!interp(d, b, f.def, Encode::Raw, false, expanded, why, message))
                return false;
            v = std::move(expanded);
        }
        const size_t from = out.size();
        out += f.raw ? v : encoded(v, enc);
        if (enc == Encode::File)
            values.push_back({ from, out.size() });
    }
    if (enc == Encode::File && !values.empty())
        no_dot_segments(out, values);
    return true;
}

} // namespace

bool interpolate(const RequestDesc& d, const Bag& b, const char* tmpl, Encode enc, std::string& out,
                 Failure& why, std::string& message)
{
    return interp(d, b, tmpl, enc, true, out, why, message);
}

//-----------------------------------------------------------------------------
// A descriptor and its values, as a dil::net::Request
//-----------------------------------------------------------------------------

namespace {

// A JSON string literal, for `body json`. Writing a document is the only thing
// this layer does with JSON that does not need dil::json, and doing it here is
// what keeps a request that merely posts from linking a parser.
std::string json_string(const std::string& s)
{
    std::string out = "\"";
    for (char c : s)
    {
        switch (c)
        {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if ((unsigned char)c < 0x20)
            {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", (unsigned char)c);
                out += buf;
            }
            else
                out += c;
            break;
        }
    }
    return out + "\"";
}

// A real's text as a JSON document may hold it. NaN and the infinities have no
// JSON spelling at all, so they become null -- which is what JSON.stringify
// does with them too.
std::string json_real(const std::string& v)
{
    char*        end = nullptr;
    const double d   = strtod(v.c_str(), &end);
    if (end == v.c_str() || *end != '\0' || isnan(d) || isinf(d))
        return "null";
    return v;
}

// Nothing bound may end a header line early: a CR or LF in a value headed for
// one would read on the wire as a header of its own, so the request fails as a
// bad field instead of being sent (dilc review pass 2, 2026-10-18). dilc
// refuses the literal defaults; this is the belt for what a caller sets.
bool header_safe(const std::string& v)
{
    return v.find('\r') == std::string::npos && v.find('\n') == std::string::npos;
}

bool file_there(const std::string& path)
{
    return ::dil::net::detail::path_kind(path) == 1;
}

bool dir_there(const std::string& path)
{
    return ::dil::net::detail::path_kind(path) == 2;
}

bool make_one(const std::string& path)
{
    return ::dil::net::detail::make_dir(path);
}

// mkdir -p, for a file result's directory. Walks the separators rather than
// recursing, so a deep path costs one pass.
bool make_dirs_(const std::string& path)
{
    if (path.empty() || dir_there(path))
        return true;

    for (size_t i = 1; i < path.size(); ++i)
    {
        if (path[i] != '/' && path[i] != '\\')
            continue;
        const std::string up = path.substr(0, i);
        // "C:" and the root itself are not made; they either are or are not.
        if (up.empty() || up == "." || up == ".." || (up.size() == 2 && up[1] == ':'))
            continue;
        if (!dir_there(up) && !make_one(up))
            return false;
    }
    return make_one(path);
}

} // namespace

bool make_directories(const std::string& path) { return make_dirs_(path); }

bool build(const RequestDesc& d, const Bag& b, Request& out, Failure& why, std::string& message)
{
    why = Failure::None;
    message.clear();

    if (!d.sendable())
    {
        why     = Failure::NotSendable;
        message = std::string(d.name ? d.name : "?") + " declares no url, so there is nowhere to send it";
        return false;
    }

    // Everything the caller had to supply, before anything goes on the wire.
    for (uint16_t i = 0; i < d.field_count; ++i)
    {
        const FieldDesc& f = d.fields[i];
        if (f.required && !b.is_set(i))
        {
            why     = Failure::MissingField;
            message = std::string("\"") + f.name + "\" was never set";
            return false;
        }
    }

    //-- where it goes --------------------------------------------------------

    std::string url;
    if (!interpolate(d, b, d.url, Encode::Url, url, why, message))
        return false;

    if (d.base && d.base[0])
    {
        std::string base;
        if (!interpolate(d, b, d.base, Encode::Url, base, why, message))
            return false;

        Url parsed;
        if (!Url::parse(base, parsed))
        {
            why     = Failure::BadUrl;
            message = "base is not an absolute URL: " + base;
            return false;
        }
        Url full;
        if (!Url::resolve(parsed, url, full))
        {
            why     = Failure::BadUrl;
            message = "\"" + url + "\" does not resolve against " + base;
            return false;
        }
        out.url = full.str();
    }
    else
    {
        Url parsed;
        if (!Url::parse(url, parsed))
        {
            why     = Failure::BadUrl;
            message = "not an absolute URL, and the block declares no base: " + url;
            return false;
        }
        out.url = parsed.str();
    }

    // A `param raw string` reaches the url unescaped, and the request line is
    // written with the path as it is: a CR, LF or space there would end the
    // line early and start a header or request of its own (dilc review
    // 2026-10-19 RN-8). Every escaped value is %-encoded by now, so anything
    // left is a raw value's.
    for (char c : out.url)
    {
        const unsigned char u = (unsigned char)c;
        if (u < 0x20 || u == 0x7F || u == ' ')
        {
            why     = Failure::BadUrl;
            message = "the url holds a control character or a space, which a request line "
                      "cannot carry: " + out.url;
            return false;
        }
    }

    out.method = d.method;

    //-- what it carries ------------------------------------------------------
    //
    // Auth first, so that a block which also declares an Authorization header
    // wins over it rather than the other way round.

    if (d.auth != AuthKind::None)
    {
        std::string a, c;
        if (!interpolate(d, b, d.auth_a, Encode::Raw, a, why, message))
            return false;
        if (d.auth != AuthKind::Bearer && !interpolate(d, b, d.auth_b, Encode::Raw, c, why, message))
            return false;

        // These land on the Authorization line, raw.
        if (!header_safe(a) || !header_safe(c))
        {
            why     = Failure::BadField;
            message = "an auth value holds a CR or LF, which cannot go in a header";
            return false;
        }

        if (d.auth == AuthKind::Basic)
            out.basic(a, c);
        else if (d.auth == AuthKind::Digest || d.auth == AuthKind::Any)
        {
            // Plain fields, not Request::digest(): that would link the Digest
            // unit into every app that has a .req. The generated code asked for
            // the unit when a block names Digest.
            out.auth_scheme   = d.auth == AuthKind::Digest ? AuthScheme::Digest : AuthScheme::Any;
            out.auth_user     = a;
            out.auth_password = c;
        }
        else
            out.bearer(a);
    }

    // The post params, kept with their declared types: a form joins them with
    // '&', a json body needs to know which ones are not strings, and a
    // multipart body needs to know which ones are files.
    struct PostPart
    {
        const FieldDesc* f;
        std::string      value;
    };
    std::vector<PostPart> post_parts;

    for (uint16_t i = 0; i < d.field_count; ++i)
    {
        const FieldDesc& f = d.fields[i];
        if (f.place == Place::Interp)
            continue;   // nowhere on the wire: only {Name} reads it

        if (f.type == FieldType::StringList)
        {
            const std::vector<std::string>* values = nullptr;
            std::vector<std::string>        from_default;
            if (b.is_set(i))
                values = &b.list(i);
            else if (f.def_list)
            {
                for (uint16_t k = 0; k < f.def_count; ++k)
                {
                    std::string one;
                    if (!interpolate(d, b, f.def_list[k], Encode::Raw, one, why, message))
                        return false;
                    from_default.push_back(std::move(one));
                }
                values = &from_default;
            }
            else
                continue;   // unset and no default: `: null`, or simply absent

            for (const std::string& v : *values)
            {
                if (f.place == Place::Header)
                {
                    if (!header_safe(v))
                    {
                        why     = Failure::BadField;
                        message = std::string("\"") + f.name +
                                  "\" holds a CR or LF, which cannot go in a header";
                        return false;
                    }
                    out.headers.add(f.name, v);
                }
                else if (f.place == Place::Post)
                    post_parts.push_back({ &f, v });
                else
                    out.param(f.name, v);
            }
            continue;
        }

        std::string v;
        if (b.is_set(i))
            v = b.text(i);
        else if (f.def)
        {
            // A default is a template the block wrote, so it interpolates;
            // a value the caller set is used exactly as it was set.
            if (!interpolate(d, b, f.def, Encode::Raw, v, why, message))
                return false;
        }
        else
            continue;   // `: null`, or a field only {Name} reads

        if (f.place == Place::Header)
        {
            if (!header_safe(v))
            {
                why     = Failure::BadField;
                message = std::string("\"") + f.name +
                          "\" holds a CR or LF, which cannot go in a header";
                return false;
            }
            out.headers.set(f.name, v);
        }
        else if (f.place == Place::Post)
            post_parts.push_back({ &f, v });
        else
            out.param(f.name, v);
    }

    //-- the body -------------------------------------------------------------
    //
    // What the block said it is made of. dilc refuses a body under a method
    // that carries none, a `param post` under `body raw` or `body file`, and a
    // `file` field anywhere but a multipart body, so the cases below are the
    // only ones that reach here.

    switch (d.body)
    {
    case BodyKind::Form:
    {
        Fields form;
        form.reserve(post_parts.size());
        for (const PostPart& p : post_parts)
            form.push_back({ p.f->name, p.value });
        if (!form.empty())
        {
            out.form(form);
            // `body form type "…"`: the declared type over the one form() wrote.
            if (d.body_type && d.body_type[0])
                out.headers.set("Content-Type", d.body_type);
        }
        break;
    }

    case BodyKind::Json:
    {
        // The values are already text in their declared type -- an int is
        // digits, a bool is true or false -- so writing the document is
        // quoting the strings and letting the rest stand. No parser is linked
        // by a request that only sends JSON.
        std::string body = "{";
        std::string list_open, list_name;
        for (size_t i = 0; i < post_parts.size(); ++i)
        {
            const PostPart& p = post_parts[i];

            // A list<string> arrives as one entry per value; they are adjacent
            // because the fields are walked in order.
            if (p.f->type == FieldType::StringList)
            {
                if (list_name != p.f->name)
                {
                    if (!list_name.empty())
                        body += "]";
                    if (body.size() > 1)
                        body += ",";
                    list_name = p.f->name;
                    body += json_string(p.f->name) + ":[";
                }
                else
                    body += ",";
                body += json_string(p.value);
                continue;
            }

            if (!list_name.empty())
            {
                body += "]";
                list_name.clear();
            }
            if (body.size() > 1)
                body += ",";
            body += json_string(p.f->name) + ":";
            if (p.f->type == FieldType::Int || p.f->type == FieldType::Bool)
                body += p.value;
            else if (p.f->type == FieldType::Real)
                body += json_real(p.value);
            else
                body += json_string(p.value);
        }
        if (!list_name.empty())
            body += "]";
        body += "}";
        out.content(body, d.body_type && d.body_type[0] ? d.body_type : "application/json");
        break;
    }

    case BodyKind::Multipart:
    {
        Multipart m;
        for (const PostPart& p : post_parts)
        {
            if (p.f->type != FieldType::File)
            {
                m.field(p.f->name, p.value);
                continue;
            }
            if (!file_there(p.value))
            {
                why     = Failure::FileWrite;
                message = std::string("\"") + p.f->name + "\" names a file that is not there: " +
                          p.value;
                return false;
            }
            m.file(p.f->name, p.value, p.f->ctype ? p.f->ctype : "");
        }
        m.apply(out);
        // `body multipart type "multipart/related"`: the declared type, with
        // the boundary the parts were written with (dilc refuses a type that
        // names a boundary of its own).
        if (d.body_type && d.body_type[0])
            out.headers.set("Content-Type", std::string(d.body_type) + "; boundary=" + m.boundary());
        break;
    }

    case BodyKind::Raw:
    {
        std::string text;
        if (!interpolate(d, b, d.body_text, Encode::Raw, text, why, message))
            return false;
        out.content(std::move(text),
                    d.body_type && d.body_type[0] ? d.body_type : "text/plain; charset=utf-8");
        break;
    }

    case BodyKind::File:
    {
        // Raw, not File: a path is a path, separators and all. What a value
        // may not do is turn a name into a directory, which is what
        // Encode::File is for -- the file result's directory and name, below.
        std::string path;
        if (!interpolate(d, b, d.body_text, Encode::Raw, path, why, message))
            return false;
        if (!file_there(path))
        {
            why     = Failure::FileWrite;
            message = "the body file is not there: " + path;
            return false;
        }
        out.upload_from = path;
        out.headers.set("Content-Type", d.body_type && d.body_type[0]
                                            ? std::string(d.body_type)
                                            : content_type_for_path(path));
        break;
    }
    }

    //-- where a file result goes ---------------------------------------------
    //
    // Opened before the request goes out rather than after it comes back: the
    // bytes are written as they arrive, so a large answer never sits in
    // memory, and a directory that cannot be made is a failure with nothing on
    // the wire.

    if (d.result == ResultKind::File)
    {
        // Encode::File for both: a bound value loses its path separators, in
        // the directory exactly as in the name, so it cannot walk the file out
        // of the tree -- while the builtin {cache}, {files} and {external}
        // holes are the tree's root, not values, and stay directories (dilc
        // review pass 2, 2026-10-18).
        std::string dir, name;
        if (!interpolate(d, b, d.file_dir, Encode::File, dir, why, message))
            return false;
        if (!interpolate(d, b, d.file_name, Encode::File, name, why, message))
            return false;
        if (name.empty())
        {
            why     = Failure::FileWrite;
            message = "the file result's name came out empty";
            return false;
        }
        if (!dir.empty() && !make_dirs_(dir))
        {
            why     = Failure::FileWrite;
            message = "cannot make the directory " + dir;
            return false;
        }
        out.download_to = dir.empty() ? name : dir + "/" + name;
    }

    //-- how it is made -------------------------------------------------------

    out.connect_timeout_ms = d.connect_timeout_ms;
    out.read_timeout_ms    = d.read_timeout_ms;
    out.first_byte_timeout_ms = d.first_byte_timeout_ms;
    out.stall_timeout_ms   = d.stall_timeout_ms;
    out.retry.attempts     = d.retry_attempts;
    out.follow_redirects   = d.follow_redirects;
    out.max_redirects      = d.max_redirects;
    out.use_cookies        = d.use_cookies;

    if (d.proxy && d.proxy[0])
        out.proxy = d.proxy;
    if (d.agent && d.agent[0] && !out.headers.has("User-Agent"))
        out.headers.set("User-Agent", d.agent);

    for (uint16_t i = 0; i < d.tls_pin_count; ++i)
        out.tls.pins.push_back(d.tls_pins[i]);
    if (d.tls_ca_pem && d.tls_ca_pem[0])
        out.tls.ca_pem = d.tls_ca_pem;
    out.tls.allow_cleartext = d.tls_cleartext;

    return true;
}

//-----------------------------------------------------------------------------
// A finished Response, as this layer states it
//-----------------------------------------------------------------------------

void fill(Outcome& o, const Response& r, const RequestDesc& d)
{
    o.status       = r.status;
    o.url          = r.url;
    o.headers      = r.headers;
    o.body         = r.body;
    o.attempts     = r.attempts;
    o.sent         = r.uploaded;
    o.received     = r.downloaded ? r.downloaded : (int64_t)r.body.size();
    o.total_ms     = (int64_t)(r.elapsed_ms + 0.5);
    o.receiving_ms = (int64_t)(r.receiving_ms + 0.5);

    if (r.error != Error::None)
    {
        o.success = false;
        o.failure = failure_of(r.error);
        o.message = r.message;
    }
    else if (r.status < 200 || r.status >= 300)
    {
        o.success = false;
        o.failure = Failure::HttpStatus;
        o.message = r.status_text.empty() ? std::string("the server did not accept it")
                                          : r.status_text;
    }
    else
    {
        // The mapping is the caller's from here: a typed result sets this to
        // false again if the body will not map.
        o.success = true;
        o.failure = Failure::None;
    }

    if (logging())
        log_line("req %s <- %s", d.name ? d.name : "?", o.summary().c_str());
}

namespace detail {

std::string text_of(int64_t v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%lld", (long long)v);
    return buf;
}

std::string text_of(double v)
{
    // real_text(): %.17g, and the JS spellings for NaN and the infinities.
    return real_text(v);
}

std::string text_of(bool v) { return v ? "true" : "false"; }

void take_body(Outcome& o, bool discard, std::string& out)
{
    if (discard)
    {
        out = std::move(o.body);
        o.body.clear();
    }
    else
        out = o.body;
}

void take_file(Response& res, Fetched& out)
{
    out.path = res.saved_to;

    const size_t slash = out.path.find_last_of("/\\");
    out.filename       = slash == std::string::npos ? out.path : out.path.substr(slash + 1);

    // An answer the server was happy with, and nothing on disk: the write is
    // the only thing that can have failed. A transfer that broke says so
    // itself, and dil::net has already removed the part of a file it wrote.
    if (res.ok() && out.path.empty())
    {
        out.why     = Failure::FileWrite;
        out.message = res.message.empty() ? std::string("nothing was written") : res.message;
    }
    else if (res.error == Error::Io && res.message.compare(0, 13, "cannot write ") == 0)
    {
        out.why     = Failure::FileWrite;
        out.message = res.message;
    }
}

void apply_file(Outcome& o, Fetched& f)
{
    if (f.why == Failure::None)
        return;
    o.success = false;
    o.failure = f.why;
    o.message = f.message;
}

void take_body(Outcome& o, bool discard, std::vector<uint8_t>& out)
{
    out.assign(o.body.begin(), o.body.end());
    if (discard)
    {
        o.body.clear();
        o.body.shrink_to_fit();
    }
}

} // namespace detail

//-----------------------------------------------------------------------------
// Sending
//-----------------------------------------------------------------------------

namespace {

// A request that never went out still has a handler to run, and it runs where
// every other completion runs: on the next frame. One path for a screen, not
// two -- a handler that clears `busy` would otherwise have to cope with being
// called before send() had returned.
struct Pending
{
    Outcome        outcome;
    OutcomeHandler handler;
};

std::vector<Pending>& pending()
{
    static std::vector<Pending> v;
    return v;
}

void run_pending()
{
    if (pending().empty())
        return;

    // Swapped out first: a handler may well send something else, and that
    // something else may fail the same way.
    std::vector<Pending> mine;
    mine.swap(pending());
    for (Pending& p : mine)
        if (p.handler)
            p.handler(std::move(p.outcome));
}

} // namespace

namespace detail {

Handle fail_later(Outcome o, OutcomeHandler h)
{
    static bool hooked = false;
    if (!hooked)
    {
        ::dil::add_frame_task_hook(&run_pending);
        hooked = true;
    }
    pending().push_back({ std::move(o), std::move(h) });
    ::dil::wake_host();
    return Handle();
}

} // namespace detail

Handle send(const RequestDesc& d, const Bag& b, OutcomeHandler on_done, Transform on_worker,
            ProgressHandler on_progress)
{
    Request     r;
    Failure     why = Failure::None;
    std::string message;

    if (!build(d, b, r, why, message))
    {
        Outcome o;
        o.success = false;
        o.failure = why;
        o.message = message;
        if (logging())
            log_line("req %s -- %s", d.name ? d.name : "?", o.summary().c_str());
        return detail::fail_later(std::move(o), std::move(on_done));
    }

    if (logging())
        log_line("req %s -> %s %s", d.name ? d.name : "?", method_name(r.method), r.url.c_str());

    r.on_worker   = std::move(on_worker);
    r.on_progress = std::move(on_progress);

    const RequestDesc* desc = &d;
    return ::dil::net::send(r, [desc, on_done](const Response& res) {
        Outcome o;
        fill(o, res, *desc);
        if (on_done)
            on_done(std::move(o));
    });
}

Outcome send_blocking(const RequestDesc& d, const Bag& b, Transform on_worker,
                      ProgressHandler on_progress)
{
    Outcome     o;
    Request     r;
    Failure     why = Failure::None;
    std::string message;

    if (!build(d, b, r, why, message))
    {
        o.success = false;
        o.failure = why;
        o.message = message;
        return o;
    }

    r.on_worker   = std::move(on_worker);
    r.on_progress = std::move(on_progress);

    const Response res = ::dil::net::send(r);
    fill(o, res, d);
    return o;
}

//-----------------------------------------------------------------------------
// The registry
//-----------------------------------------------------------------------------
//
// One entry per block, added by the generated .cpp at start-up: a pointer to
// static const data, and nothing constructed. What *reads* the registry --
// make_request(), prepare_request() -- is dil_net_req_map.cpp, so an app that
// only uses the generated classes links a table and none of the code that
// walks it.

namespace {

std::vector<const RequestDesc*>& registry()
{
    static std::vector<const RequestDesc*> v;
    return v;
}

} // namespace

// A later registration of an id replaces the earlier one in its place. An app
// registers each id once; the preview registers them again from every screen
// it hot-reloads, and the newest code is the one whose descriptors are still
// loaded.
void register_requests(const RequestDesc* const* descs, size_t n)
{
    std::vector<const RequestDesc*>& all = registry();
    all.reserve(all.size() + n);
    for (size_t i = 0; i < n; ++i)
    {
        const RequestDesc* d = descs[i];
        if (!d)
            continue;
        bool replaced = false;
        for (const RequestDesc*& have : all)
            if (have->id && d->id && strcmp(have->id, d->id) == 0)
            {
                have     = d;
                replaced = true;
                break;
            }
        if (!replaced)
            all.push_back(d);
    }
}

const RequestDesc* find_request(const char* id)
{
    if (!id)
        return nullptr;
    for (const RequestDesc* d : registry())
        if (d->id && strcmp(d->id, id) == 0)
            return d;
    return nullptr;
}

size_t request_count() { return registry().size(); }

const RequestDesc* request_at(size_t i)
{
    return i < registry().size() ? registry()[i] : nullptr;
}

} // namespace req
} // namespace net
} // namespace dil
