// dilc --lsp: see dil_lsp.h.
//
// Host-side code, built with the full standard library like the rest of dilc.
//
// The shape of it:
//
//   * a reader thread turns stdin into framed messages;
//   * the main thread answers requests (completion, hover, definition, symbols)
//     from its own lexer/parser reading of the sources -- which has to work on a
//     file that is half typed, so completion looks at the text around the cursor
//     rather than at a tree;
//   * a worker thread runs `dilc --check` on what changed, after a short quiet
//     period, and publishes what it printed as diagnostics.

#include "dil_lsp.h"
#include "dil_format.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "dil_ast.h"
#include "dil_lexer.h"
#include "dil_loader.h"
#include "dil_parser.h"
#include "dil_sema.h"

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <fcntl.h>
#  include <io.h>
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <signal.h>
#  include <sys/wait.h>
#  include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace dilc {
namespace {

//-----------------------------------------------------------------------------
// JSON
//-----------------------------------------------------------------------------

struct Json
{
    enum class T { Null, Bool, Num, Str, Arr, Obj };

    T                                          t = T::Null;
    bool                                       b = false;
    double                                     n = 0;
    std::string                                s;
    std::vector<Json>                          a;
    std::vector<std::pair<std::string, Json>>  o;

    static Json Null() { return Json(); }
    static Json Bool(bool v) { Json j; j.t = T::Bool; j.b = v; return j; }
    static Json Num(double v) { Json j; j.t = T::Num; j.n = v; return j; }
    static Json Str(std::string v) { Json j; j.t = T::Str; j.s = std::move(v); return j; }
    static Json Arr() { Json j; j.t = T::Arr; return j; }
    static Json Obj() { Json j; j.t = T::Obj; return j; }

    Json& set(const std::string& k, Json v)
    {
        for (auto& kv : o)
            if (kv.first == k)
            {
                kv.second = std::move(v);
                return *this;
            }
        o.emplace_back(k, std::move(v));
        return *this;
    }
    Json& push(Json v)
    {
        a.push_back(std::move(v));
        return *this;
    }

    const Json* find(const std::string& k) const
    {
        if (t != T::Obj)
            return nullptr;
        for (const auto& kv : o)
            if (kv.first == k)
                return &kv.second;
        return nullptr;
    }
    std::string str(const std::string& k, const std::string& def = "") const
    {
        const Json* j = find(k);
        return j && j->t == T::Str ? j->s : def;
    }
    double num(const std::string& k, double def = 0) const
    {
        const Json* j = find(k);
        return j && j->t == T::Num ? j->n : def;
    }
    // A number a client sends where an int goes (a line, a column, a
    // version): clamped to int's range, NaN as `def` -- a cast of 1e20 or NaN
    // to int is undefined.
    int integer(const std::string& k, int def = 0) const
    {
        const double v = num(k, (double)def);
        if (!(v == v))
            return def;
        if (v >= 2147483647.0)
            return 2147483647;
        if (v <= -2147483648.0)
            return (-2147483647 - 1);
        return (int)v;
    }
    bool flag(const std::string& k, bool def = false) const
    {
        const Json* j = find(k);
        return j && j->t == T::Bool ? j->b : def;
    }
};

void append_utf8(std::string& out, unsigned cp)
{
    if (cp < 0x80)
        out.push_back((char)cp);
    else if (cp < 0x800)
    {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
    else if (cp < 0x10000)
    {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
    else
    {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

class JsonParser
{
public:
    explicit JsonParser(const std::string& s) : s_(s) {}

    bool parse(Json& out)
    {
        ws();
        if (!value(out))
            return false;
        ws();
        return true;
    }

private:
    const std::string& s_;
    size_t             i_ = 0;
    int                depth_ = 0;

    // LSP messages nest a dozen levels; a hostile one a million deep would
    // overflow even dilc's 256 MB stack (dilc review 2026-10-19, L-11), so
    // past this the message is refused as unparsable (-32700).
    static constexpr int kMaxDepth = 4096;

    void ws()
    {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r'))
            ++i_;
    }

    bool lit(const char* w)
    {
        const size_t n = std::strlen(w);
        if (s_.compare(i_, n, w) != 0)
            return false;
        i_ += n;
        return true;
    }

    bool value(Json& out)
    {
        if (depth_ >= kMaxDepth)
            return false;
        ++depth_;
        const bool ok = value_at(out);
        --depth_;
        return ok;
    }

    bool value_at(Json& out)
    {
        if (i_ >= s_.size())
            return false;
        const char c = s_[i_];
        if (c == '{')
        {
            ++i_;
            out = Json::Obj();
            ws();
            if (i_ < s_.size() && s_[i_] == '}')
            {
                ++i_;
                return true;
            }
            for (;;)
            {
                ws();
                std::string k;
                if (!string(k))
                    return false;
                ws();
                if (i_ >= s_.size() || s_[i_] != ':')
                    return false;
                ++i_;
                ws();
                Json v;
                if (!value(v))
                    return false;
                out.o.emplace_back(std::move(k), std::move(v));
                ws();
                if (i_ < s_.size() && s_[i_] == ',')
                {
                    ++i_;
                    continue;
                }
                if (i_ < s_.size() && s_[i_] == '}')
                {
                    ++i_;
                    return true;
                }
                return false;
            }
        }
        if (c == '[')
        {
            ++i_;
            out = Json::Arr();
            ws();
            if (i_ < s_.size() && s_[i_] == ']')
            {
                ++i_;
                return true;
            }
            for (;;)
            {
                ws();
                Json v;
                if (!value(v))
                    return false;
                out.a.push_back(std::move(v));
                ws();
                if (i_ < s_.size() && s_[i_] == ',')
                {
                    ++i_;
                    continue;
                }
                if (i_ < s_.size() && s_[i_] == ']')
                {
                    ++i_;
                    return true;
                }
                return false;
            }
        }
        if (c == '"')
        {
            std::string v;
            if (!string(v))
                return false;
            out = Json::Str(std::move(v));
            return true;
        }
        if (lit("true"))  { out = Json::Bool(true);  return true; }
        if (lit("false")) { out = Json::Bool(false); return true; }
        if (lit("null"))  { out = Json::Null();      return true; }
        // A number.
        const size_t start = i_;
        if (i_ < s_.size() && (s_[i_] == '-' || s_[i_] == '+'))
            ++i_;
        while (i_ < s_.size() && (std::isdigit((unsigned char)s_[i_]) || s_[i_] == '.' ||
                                  s_[i_] == 'e' || s_[i_] == 'E' || s_[i_] == '-' || s_[i_] == '+'))
            ++i_;
        if (i_ == start)
            return false;
        out = Json::Num(std::strtod(s_.substr(start, i_ - start).c_str(), nullptr));
        return true;
    }

    static int hex(char c)
    {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool hex4(unsigned& v)
    {
        if (i_ + 4 > s_.size())
            return false;
        v = 0;
        for (int k = 0; k < 4; ++k)
        {
            const int h = hex(s_[i_ + k]);
            if (h < 0)
                return false;
            v = v * 16 + (unsigned)h;
        }
        i_ += 4;
        return true;
    }

    bool string(std::string& out)
    {
        if (i_ >= s_.size() || s_[i_] != '"')
            return false;
        ++i_;
        while (i_ < s_.size())
        {
            const char c = s_[i_++];
            if (c == '"')
                return true;
            if (c != '\\')
            {
                out.push_back(c);
                continue;
            }
            if (i_ >= s_.size())
                return false;
            const char e = s_[i_++];
            switch (e)
            {
            case 'n': out.push_back('\n'); break;
            case 't': out.push_back('\t'); break;
            case 'r': out.push_back('\r'); break;
            case 'b': out.push_back('\b'); break;
            case 'f': out.push_back('\f'); break;
            case '/': out.push_back('/'); break;
            case '\\': out.push_back('\\'); break;
            case '"': out.push_back('"'); break;
            case 'u':
            {
                unsigned cp;
                if (!hex4(cp))
                    return false;
                // A pair makes one code point; a lone half (or a high one
                // followed by anything but a low one) is U+FFFD, not CESU
                // bytes or an out-of-range value (dilc review 2026-10-19, L-19).
                if (cp >= 0xD800 && cp < 0xDC00)
                {
                    unsigned lo = 0;
                    if (i_ + 5 < s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u')
                    {
                        const size_t keep = i_;
                        i_ += 2;
                        if (!hex4(lo))
                            return false;
                        if (lo >= 0xDC00 && lo < 0xE000)
                        {
                            append_utf8(out, 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00));
                            break;
                        }
                        i_ = keep;   // the next escape is read on its own
                    }
                    cp = 0xFFFD;
                }
                else if (cp >= 0xDC00 && cp < 0xE000)
                    cp = 0xFFFD;
                append_utf8(out, cp);
                break;
            }
            default: return false;
            }
        }
        return false;
    }
};

// Bytes that are not UTF-8 (a file in another encoding, quoted in a message)
// would make the whole message invalid JSON: they are sent as U+FFFD.
void write_json_string(std::string& out, const std::string& s)
{
    out.push_back('"');
    for (size_t i = 0; i < s.size();)
    {
        const unsigned char c = (unsigned char)s[i];
        if (c == '"')       { out += "\\\""; ++i; continue; }
        if (c == '\\')      { out += "\\\\"; ++i; continue; }
        if (c == '\n')      { out += "\\n"; ++i; continue; }
        if (c == '\r')      { out += "\\r"; ++i; continue; }
        if (c == '\t')      { out += "\\t"; ++i; continue; }
        if (c < 0x20)
        {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
            ++i;
            continue;
        }
        if (c < 0x80)
        {
            out.push_back((char)c);
            ++i;
            continue;
        }
        // Strict UTF-8 (RFC 3629): no C0/C1 or F5..FF lead, no overlong form,
        // no surrogate, nothing past U+10FFFF -- the old test took any lead
        // with the right count of continuation bytes, and `ED A0 80` (a
        // surrogate) went to the client as invalid UTF-8 in the JSON (dilc
        // review 2026-11-04h).
        size_t len = c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
        bool   ok  = len != 0 && i + len <= s.size();
        for (size_t k = 1; ok && k < len; ++k)
            ok = ((unsigned char)s[i + k] & 0xC0) == 0x80;
        if (ok && len >= 3)
        {
            const unsigned char c1 = (unsigned char)s[i + 1];
            ok = !(c == 0xE0 && c1 < 0xA0) && !(c == 0xED && c1 >= 0xA0) && !(c == 0xF0 && c1 < 0x90) &&
                 !(c == 0xF4 && c1 >= 0x90);
        }
        if (!ok)
        {
            out += "\xEF\xBF\xBD";
            ++i;
            continue;
        }
        out.append(s, i, len);
        i += len;
    }
    out.push_back('"');
}

void write_json(std::string& out, const Json& j)
{
    switch (j.t)
    {
    case Json::T::Null: out += "null"; break;
    case Json::T::Bool: out += j.b ? "true" : "false"; break;
    case Json::T::Num:
    {
        char buf[40];
        // The cast only for a value long long holds: an id of 1e300 (a
        // client's to choose; it is echoed back) made the cast undefined, and
        // NaN or infinity wrote `nan` / `inf`, which is not JSON (dilc review
        // 2026-11-04h).
        if (!(j.n == j.n) || j.n > 1.7e308 || j.n < -1.7e308)
            std::snprintf(buf, sizeof(buf), "null");
        else if (j.n >= -9.2e18 && j.n <= 9.2e18 && j.n == (double)(long long)j.n)
            std::snprintf(buf, sizeof(buf), "%lld", (long long)j.n);
        else
            std::snprintf(buf, sizeof(buf), "%.9g", j.n);
        out += buf;
        break;
    }
    case Json::T::Str: write_json_string(out, j.s); break;
    case Json::T::Arr:
        out.push_back('[');
        for (size_t i = 0; i < j.a.size(); ++i)
        {
            if (i)
                out.push_back(',');
            write_json(out, j.a[i]);
        }
        out.push_back(']');
        break;
    case Json::T::Obj:
        out.push_back('{');
        for (size_t i = 0; i < j.o.size(); ++i)
        {
            if (i)
                out.push_back(',');
            write_json_string(out, j.o[i].first);
            out.push_back(':');
            write_json(out, j.o[i].second);
        }
        out.push_back('}');
        break;
    }
}

//-----------------------------------------------------------------------------
// Paths and URIs
//-----------------------------------------------------------------------------

// The key two spellings of one path share: absolute, forward slashes, and on
// Windows lower case (the client says `d%3A`, the build `D:`).
std::string path_key(const std::string& p)
{
    std::error_code ec;
    std::string     k = fs::weakly_canonical(fs::u8path(p), ec).generic_u8string();
    if (ec)
        k = p;
#ifdef _WIN32
    for (char& c : k)
        c = (char)std::tolower((unsigned char)c);
#endif
    return k;
}

int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string uri_to_path(const std::string& uri)
{
    if (uri.compare(0, 7, "file://") != 0)
        return uri;
    std::string rest = uri.substr(7);
    // file:///D:/x -> /D:/x ; file://localhost/x -> /x ; file://server/share/x
    // (a UNC path) -> //server/share/x, which std::filesystem and Windows read
    // as \\server\share\x (dilc review 2026-10-19).
    if (rest.compare(0, 10, "localhost/") == 0)
        rest.erase(0, 9);
    else if (!rest.empty() && rest[0] != '/')
        rest.insert(0, "//");
    std::string out;
    for (size_t i = 0; i < rest.size(); ++i)
    {
        if (rest[i] == '%' && i + 2 < rest.size() + 0 && hexval(rest[i + 1]) >= 0 && hexval(rest[i + 2]) >= 0)
        {
            out.push_back((char)(hexval(rest[i + 1]) * 16 + hexval(rest[i + 2])));
            i += 2;
        }
        else
            out.push_back(rest[i]);
    }
#ifdef _WIN32
    if (out.size() >= 3 && out[0] == '/' && out[2] == ':')
        out.erase(0, 1);
#endif
    return out;
}

std::string path_to_uri(const std::string& path)
{
    std::string p = path;
    for (char& c : p)
        if (c == '\\')
            c = '/';
    std::string out = "file://";
    if (p.compare(0, 2, "//") == 0)
        p.erase(0, 2);   // UNC: //server/share/x -> file://server/share/x
    else if (!p.empty() && p[0] != '/')
        out += '/';
    for (const unsigned char c : p)
    {
        if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':')
            out.push_back((char)c);
        else
        {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            out += buf;
        }
    }
    return out;
}

bool read_text(const fs::path& p, std::string& out)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF && (unsigned char)out[1] == 0xBB &&
        (unsigned char)out[2] == 0xBF)
        out.erase(0, 3);
    return true;
}

std::string lower(std::string s)
{
    for (char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

// Never path::string() on Windows: it converts to the ANSI code page and throws
// on a character outside it (dilc review 2026-10-19, L-1).
std::string ext_of(const std::string& path)
{
    const size_t slash = path.find_last_of("/\\");
    const size_t name  = slash == std::string::npos ? 0 : slash + 1;
    const size_t dot   = path.rfind('.');
    // `.dil` alone is a file named so, with no extension (as std::filesystem says).
    if (dot == std::string::npos || dot <= name)
        return std::string();
    return lower(path.substr(dot));
}

// The spelling a path has on disk: an import written `../LIB/Widget.dil` names
// lib/widget.dil on a case-blind file system, and the editor knows the file by
// its real name (dilc review 2026-10-19, L-7). The path as given when it does
// not exist.
std::string disk_spelling(const std::string& path)
{
    std::error_code ec;
    const fs::path  abs = fs::absolute(fs::u8path(path), ec);
    if (ec)
        return path;
#ifdef _WIN32
    // Each name as the directory lists it (FindFirstFileW), so a junction or a
    // symlink on the way stays the path the user knows -- GetFinalPathName
    // would resolve those too.
    const std::wstring g = abs.lexically_normal().generic_wstring();
    std::vector<std::wstring> parts;
    {
        size_t a = 0;
        for (size_t b; (b = g.find(L'/', a)) != std::wstring::npos; a = b + 1)
            parts.push_back(g.substr(a, b - a));
        parts.push_back(g.substr(a));
    }
    std::wstring out;
    size_t       k = 0;
    if (g.compare(0, 2, L"//") == 0 && parts.size() >= 4)
    {
        out = L"//" + parts[2] + L"/" + parts[3];   // //server/share
        k   = 4;
    }
    else if (!parts.empty() && parts[0].size() == 2 && parts[0][1] == L':')
    {
        out = std::wstring(1, (wchar_t)std::towupper(parts[0][0])) + L":";
        k   = 1;
    }
    else
        return abs.lexically_normal().generic_u8string();
    bool found = true;
    for (; k < parts.size(); ++k)
    {
        if (parts[k].empty())
            continue;
        const std::wstring probe = out + L"/" + parts[k];
        WIN32_FIND_DATAW   fd;
        HANDLE             h = found && parts[k].find_first_of(L"*?") == std::wstring::npos
                                   ? FindFirstFileW(probe.c_str(), &fd)
                                   : INVALID_HANDLE_VALUE;
        if (h != INVALID_HANDLE_VALUE)
        {
            out += L"/" + std::wstring(fd.cFileName);
            FindClose(h);
        }
        else
        {
            found = false;   // the rest as written
            out   = probe;
        }
    }
    return fs::path(out).generic_u8string();
#else
    const fs::path c = fs::weakly_canonical(abs, ec);
    return (ec ? abs.lexically_normal() : c).generic_u8string();
#endif
}

//-----------------------------------------------------------------------------
// Text positions. LSP counts UTF-16 units on a 0-based line; dilc counts bytes
// on a 1-based one.
//-----------------------------------------------------------------------------

struct Text
{
    std::string         s;
    std::vector<size_t> starts;   // offset of each line

    void set(std::string text)
    {
        s = std::move(text);
        starts.assign(1, 0);
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] == '\n')
                starts.push_back(i + 1);
    }

    size_t lines() const { return starts.size(); }

    // A client's line number made one of this text's: code indexes `starts`
    // with it, and a stale or hostile position must not read past it.
    int clamp_line(int line) const
    {
        return std::max(0, std::min(line, (int)starts.size() - 1));
    }

    size_t line_end(size_t line) const
    {
        if (line + 1 < starts.size())
        {
            size_t e = starts[line + 1] - 1;   // before the '\n'
            if (e > starts[line] && s[e - 1] == '\r')
                --e;
            return e;
        }
        return s.size();
    }

    // LSP position -> byte offset.
    size_t offset(int line, int utf16) const
    {
        if (line < 0)
            return 0;
        if ((size_t)line >= starts.size())
            return s.size();
        size_t       i   = starts[(size_t)line];
        const size_t end = line_end((size_t)line);
        int          u   = 0;
        while (i < end && u < utf16)
        {
            const unsigned char c = (unsigned char)s[i];
            const size_t        len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
            u += len == 4 ? 2 : 1;
            i += len;
        }
        return std::min(i, end);
    }

    // Byte offset -> LSP position.
    void position(size_t off, int& line, int& utf16) const
    {
        off = std::min(off, s.size());
        size_t lo = 0, hi = starts.size();
        while (hi - lo > 1)
        {
            const size_t mid = (lo + hi) / 2;
            if (starts[mid] <= off)
                lo = mid;
            else
                hi = mid;
        }
        line = (int)lo;
        int    u = 0;
        size_t i = starts[lo];
        while (i < off && i < s.size())
        {
            const unsigned char c = (unsigned char)s[i];
            const size_t        len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
            u += len == 4 ? 2 : 1;
            i += len;
        }
        utf16 = u;
    }

    // dilc's Loc (1-based line, 1-based byte column) -> byte offset.
    size_t offset_of(const Loc& l) const
    {
        if (l.line < 1 || (size_t)l.line > starts.size())
            return s.size();
        const size_t base = starts[(size_t)l.line - 1];
        return std::min(base + (size_t)std::max(0, l.col - 1), line_end((size_t)l.line - 1));
    }
};

bool is_ident_char(char c)
{
    return std::isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80;
}

// The end of the token that starts at `off`: a name, a quoted string, or one character.
size_t token_end(const std::string& s, size_t off)
{
    if (off >= s.size())
        return off;
    if (is_ident_char(s[off]))
    {
        size_t e = off;
        while (e < s.size() && is_ident_char(s[e]))
            ++e;
        return e;
    }
    if (s[off] == '"' || s[off] == '\'')
    {
        size_t e = off + 1;
        while (e < s.size() && s[e] != s[off] && s[e] != '\n')
        {
            if (s[e] == '\\' && e + 1 < s.size())
                ++e;
            ++e;
        }
        return e < s.size() && s[e] == s[off] ? e + 1 : e;
    }
    return off + 1;
}

Json make_range(const Text& t, size_t from, size_t to)
{
    int l1, c1, l2, c2;
    t.position(from, l1, c1);
    t.position(to, l2, c2);
    Json start = Json::Obj();
    start.set("line", Json::Num(l1)).set("character", Json::Num(c1));
    Json end = Json::Obj();
    end.set("line", Json::Num(l2)).set("character", Json::Num(c2));
    Json r = Json::Obj();
    r.set("start", start).set("end", end);
    return r;
}

//-----------------------------------------------------------------------------
// Scanning text the way DIL's lexer does, without a parse: matching braces,
// where a statement ends, whether an offset is inside a string or a comment.
//-----------------------------------------------------------------------------

// Skips a string, a character literal or a comment that starts at `i`; returns
// the offset after it, or `i` if none starts there.
size_t skip_literal(const std::string& s, size_t i)
{
    const size_t n = s.size();
    if (i >= n)
        return i;
    const char c = s[i];
    if (c == '/' && i + 1 < n && s[i + 1] == '/')
    {
        while (i < n && s[i] != '\n')
            ++i;
        return i;
    }
    if (c == '/' && i + 1 < n && s[i + 1] == '*')
    {
        i += 2;
        while (i + 1 < n && !(s[i] == '*' && s[i + 1] == '/'))
            ++i;
        return std::min(n, i + 2);
    }
    if (c == '"' || c == '`' || c == '\'')
    {
        // C++'s 'x' and '\x' in a native block: three or four bytes, whatever they are.
        if (c == '\'' && i + 2 < n && s[i + 1] != '\\' && s[i + 2] == '\'')
            return i + 3;
        if (c == '\'' && i + 3 < n && s[i + 1] == '\\' && s[i + 3] == '\'')
            return i + 4;
        size_t e = i + 1;
        while (e < n && s[e] != c && (s[e] != '\n' || c == '`'))
        {
            if (s[e] == '\\' && e + 1 < n)
                ++e;
            ++e;
        }
        return e < n && s[e] == c ? e + 1 : e;
    }
    return i;
}

// The offset just after the `}` matching the first `{` at or after `from`, or
// npos when there is none.
size_t match_brace(const std::string& s, size_t from)
{
    size_t i = from;
    while (i < s.size() && s[i] != '{')
    {
        const size_t sk = skip_literal(s, i);
        i = sk > i ? sk : i + 1;
    }
    int depth = 0;
    while (i < s.size())
    {
        const size_t sk = skip_literal(s, i);
        if (sk > i)
        {
            i = sk;
            continue;
        }
        if (s[i] == '{')
            ++depth;
        else if (s[i] == '}' && --depth == 0)
            return i + 1;
        ++i;
    }
    return std::string::npos;
}

// The end of a one-line-ish declaration (`property int x: foo(1,\n 2)`): the
// newline or `;` that closes it at bracket depth 0.
size_t statement_end(const std::string& s, size_t from)
{
    int    depth = 0;
    size_t i     = from;
    while (i < s.size())
    {
        const size_t sk = skip_literal(s, i);
        if (sk > i)
        {
            i = sk;
            continue;
        }
        const char c = s[i];
        if (c == '(' || c == '[' || c == '{')
            ++depth;
        else if (c == ')' || c == ']' || c == '}')
        {
            if (depth == 0)
                return i;
            --depth;
        }
        else if ((c == '\n' || c == ';') && depth == 0)
            return i;
        ++i;
    }
    return s.size();
}

// Whether `off` is inside a string or a comment (the line's, for a string).
bool in_string_or_comment(const std::string& s, size_t off, bool* in_comment = nullptr)
{
    size_t i = 0;
    while (i < off && i < s.size())
    {
        const size_t sk = skip_literal(s, i);
        if (sk > i)
        {
            const bool comment = s[i] == '/';
            // Closed: a string that ends in its own quote, a block comment that ends in */.
            // The cursor at the end of one that is not closed is still typing inside it.
            const bool closed = comment ? (s[i + 1] == '*' && sk - i >= 4 && s[sk - 1] == '/' && s[sk - 2] == '*')
                                        : (sk - i >= 2 && s[sk - 1] == s[i]);
            if (off > i && (off < sk || (off == sk && !closed)))
            {
                if (in_comment)
                    *in_comment = comment;
                return true;
            }
            i = sk;
        }
        else
            ++i;
    }
    return false;
}

//-----------------------------------------------------------------------------
// Running dilc --check
//-----------------------------------------------------------------------------

#ifdef _WIN32
std::wstring widen(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

// The Microsoft C runtime's rules for one argument on a command line.
std::wstring quote_arg(const std::wstring& a)
{
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return a;
    std::wstring out = L"\"";
    for (size_t i = 0;; ++i)
    {
        size_t backslashes = 0;
        while (i < a.size() && a[i] == L'\\')
        {
            ++i;
            ++backslashes;
        }
        if (i == a.size())
        {
            out.append(backslashes * 2, L'\\');
            break;
        }
        if (a[i] == L'"')
        {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
        }
        else
        {
            out.append(backslashes, L'\\');
            out.push_back(a[i]);
        }
    }
    out.push_back(L'"');
    return out;
}
#endif

// Runs a program with no window and no stdin, and collects what it writes to
// stdout and stderr. False if it could not be started.
//
// A deadline of 0 waits however long the child takes. Past the deadline, or
// once `*cancel` goes true, the child is killed and reaped rather than wedging
// the caller forever -- a hung `dilc --check` held the diagnostics worker and
// shutdown with it (dilc review pass 2, 2026-10-18). `*timed_out` says the
// child was killed; the output is whatever it wrote first.
bool run_process(const std::vector<std::string>& args, std::string& output, int& code,
                 int deadline_ms = 0, const std::atomic<bool>* cancel = nullptr,
                 bool* timed_out = nullptr)
{
    output.clear();
    code = -1;
    if (timed_out)
        *timed_out = false;
    const auto started = std::chrono::steady_clock::now();
    const auto over    = [&] {
        return deadline_ms > 0 &&
               std::chrono::steady_clock::now() - started >= std::chrono::milliseconds(deadline_ms);
    };
#ifdef _WIN32
    std::wstring cmd;
    for (size_t i = 0; i < args.size(); ++i)
    {
        if (i)
            cmd.push_back(L' ');
        cmd += quote_arg(widen(args[i]));
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0))
        return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si{};
    si.cb         = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = nul;
    si.hStdOutput = wr;
    si.hStdError  = wr;

    PROCESS_INFORMATION pi{};
    const BOOL          ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                                            nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE)
        CloseHandle(nul);
    if (!ok)
    {
        CloseHandle(rd);
        return false;
    }
    // The pipe is drained on its own thread: a child that hangs without
    // writing blocks ReadFile, and the deadline has to run beside it.
    std::thread pump([&] {
        char  buf[4096];
        DWORD got = 0;
        while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0)
            output.append(buf, got);
    });
    bool killed = false;
    for (;;)
    {
        if (WaitForSingleObject(pi.hProcess, 100) == WAIT_OBJECT_0)
            break;
        if (over() || (cancel && cancel->load()))
        {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, INFINITE);
            killed = true;
            break;
        }
    }
    pump.join();
    CloseHandle(rd);
    DWORD ec = 0;
    GetExitCodeProcess(pi.hProcess, &ec);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    code = (int)ec;
    if (timed_out)
        *timed_out = killed;
    return true;
#else
    // The argument vector is built BEFORE fork(): the server has other
    // threads, and between fork() and exec() a multithreaded process may only
    // make async-signal-safe calls -- a push_back's malloc there can deadlock
    // on a lock another thread held at the fork (dilc review 2026-11-04h).
    std::vector<char*> argv;
    for (const std::string& a : args)
        argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    if (argv.size() < 2)
        return false;
    int fds[2];
    if (pipe(fds) != 0)
        return false;
    const pid_t pid = fork();
    if (pid < 0)
    {
        close(fds[0]);
        close(fds[1]);
        return false;
    }
    if (pid == 0)
    {
        const int nul = open("/dev/null", O_RDONLY);
        if (nul >= 0)
            dup2(nul, 0);
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        execv(argv[0], argv.data());
        _exit(127);
    }
    close(fds[1]);
    // Drained on its own thread, as on Windows: the deadline must not sit
    // behind a read() that never returns.
    std::thread pump([&] {
        char    buf[4096];
        ssize_t n;
        while ((n = read(fds[0], buf, sizeof(buf))) > 0)
            output.append(buf, (size_t)n);
    });
    int  status = 0;
    bool killed = false;
    for (;;)
    {
        const pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid || r < 0)
            break;
        if (over() || (cancel && cancel->load()))
        {
            ::kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            killed = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    pump.join();
    close(fds[0]);
    code = !killed && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (timed_out)
        *timed_out = killed;
    return true;
#endif
}

// A positive millisecond count from the environment, or `fallback`. The CRT's
// C4996 on getenv is silenced here, as dil_main.cpp does: dilc only reads it.
int env_ms(const char* name, int fallback)
{
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* e = std::getenv(name);
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    if (e)
    {
        const int v = std::atoi(e);
        if (v > 0)
            return v;
    }
    return fallback;
}

// How long one `dilc --check` child may take before the worker kills it and
// says so. The environment may shorten it, which the probes use.
int check_deadline_ms()
{
    static const int ms = env_ms("DILC_LSP_CHECK_DEADLINE_MS", 30000);
    return ms;
}

// ...and how long one workspace/symbol scan may parse on the main thread
// before it answers with what it has (dilc review pass 2, 2026-10-18).
int wsym_budget_ms()
{
    static const int ms = env_ms("DILC_LSP_WSYM_BUDGET_MS", 2000);
    return ms;
}

std::string self_path(const std::string& argv0)
{
#ifdef _WIN32
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if (n > 0 && n < sizeof(buf) / sizeof(buf[0]))
        return fs::path(std::wstring(buf, n)).generic_u8string();
#else
    std::error_code ec;
    const fs::path  p = fs::read_symlink("/proc/self/exe", ec);
    if (!ec)
        return p.string();
#endif
    std::error_code ec2;
    const fs::path  a = fs::absolute(fs::u8path(argv0), ec2);
    return ec2 ? argv0 : a.generic_u8string();
}

//-----------------------------------------------------------------------------
// The app's build description: what dil_app() says in CMakeLists.txt
//-----------------------------------------------------------------------------

struct CMakeCall
{
    std::string              name;
    std::vector<std::string> args;
};

// The commands of a CMakeLists.txt with their arguments, unquoted. Variables
// are not expanded here; `set()` and `list(APPEND)` are gathered by the caller.
std::vector<CMakeCall> parse_cmake(const std::string& s)
{
    std::vector<CMakeCall> calls;
    size_t                 i = 0;
    const size_t           n = s.size();
    while (i < n)
    {
        const char c = s[i];
        if (c == '#')
        {
            // A bracket comment #[[ ... ]] is rare here; a line comment is not.
            if (s.compare(i, 3, "#[[") == 0)
            {
                const size_t e = s.find("]]", i + 3);
                i = e == std::string::npos ? n : e + 2;
            }
            else
                while (i < n && s[i] != '\n')
                    ++i;
            continue;
        }
        if (c == '"')
        {
            ++i;
            while (i < n && s[i] != '"')
                i += s[i] == '\\' ? 2 : 1;
            ++i;
            continue;
        }
        if (!(std::isalpha((unsigned char)c) || c == '_'))
        {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < n && (std::isalnum((unsigned char)s[e]) || s[e] == '_'))
            ++e;
        const std::string name = s.substr(i, e - i);
        size_t            p    = e;
        while (p < n && (s[p] == ' ' || s[p] == '\t'))
            ++p;
        if (p >= n || s[p] != '(')
        {
            i = e;
            continue;
        }
        // The arguments, to the matching ')'.
        CMakeCall call;
        call.name = lower(name);
        ++p;
        int         depth = 1;
        std::string cur;
        bool        have = false;
        auto        flush = [&]() {
            if (have)
                call.args.push_back(cur);
            cur.clear();
            have = false;
        };
        while (p < n && depth > 0)
        {
            const char ch = s[p];
            if (ch == '#')
            {
                while (p < n && s[p] != '\n')
                    ++p;
                continue;
            }
            if (ch == '"')
            {
                ++p;
                have = true;
                while (p < n && s[p] != '"')
                {
                    if (s[p] == '\\' && p + 1 < n)
                        ++p;
                    cur.push_back(s[p++]);
                }
                ++p;
                continue;
            }
            if (ch == '(')
            {
                ++depth;
                cur.push_back(ch);
                have = true;
                ++p;
                continue;
            }
            if (ch == ')')
            {
                if (--depth == 0)
                {
                    ++p;
                    break;
                }
                cur.push_back(ch);
                ++p;
                continue;
            }
            if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r')
            {
                flush();
                ++p;
                continue;
            }
            cur.push_back(ch);
            have = true;
            ++p;
        }
        flush();
        calls.push_back(std::move(call));
        i = p;
    }
    return calls;
}

struct AppConfig
{
    bool                     found = false;
    std::string              cmake;          // the CMakeLists.txt it came from
    std::string              dir;            // ...and its directory
    std::string              style;
    bool                     em_font_sizes = false;   // FONT_SIZES em
    bool                     argb_colors = false;
    bool                     regex      = false;
    bool                     audio      = false;   // AUDIO: --module audio
    bool                     inbound    = false;   // LINKS / SHARE_IN: --module inbound
    bool                     dynamic    = false;   // DYNAMIC: --module dynamic (Host { })
    bool                     tray       = false;   // SYSTEM_TRAY: --module tray (SystemTrayIcon { })
    bool                     accessibility = false;   // ACCESSIBILITY: --accessibility
    bool                     lint       = false;   // LINT: --lint (dil_lint.cmake)
    bool                     sqlite_system = false;   // SQLITE system: --sqlite android
    int                      max_passes = 0;
    std::vector<std::string> requests, queries, dil_files;
    std::vector<std::string> routes;          // ROUTES: --routes, one .nav each
    std::vector<std::string> image_formats;   // IMAGE_WEBP ...: --image-formats webp,...
    std::vector<std::string> links;           // LINKS: a .nav's --links a,b
    std::vector<std::string> dyn_components;  // DYNAMIC <Name>...: the build's --dyn (see build_check_args)
    std::string              request_ns, query_ns;
    std::string              ns;              // NAMESPACE: a .nav's --namespace
};

// What the build's argument splitters take as a keyword: dil/cmake's helpers
// end a keyword's values at any `^[A-Z][A-Z_0-9]+$` word (dil_text.cmake,
// dil_dynamic.cmake, dil_inbound.cmake, dil_audio.cmake), so a keyword this
// server has no use for still ends the list before it, whatever the order
// (dilc review 2026-10-19, L-2). Two letters or more, as those helpers say:
// a one-letter DYNAMIC component name stays a value.
bool is_cmake_keyword(const std::string& a)
{
    if (a.size() < 2 || !(a[0] >= 'A' && a[0] <= 'Z'))
        return false;
    for (const char c : a)
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
            return false;
    return true;
}

// The dil_app() keywords whose words this server reads (the rest only end a
// list). tests/regress/compiler-1019/lsp/fix/check_keyword_table.py keeps
// it in step with dil/CMakeLists.txt's and dil/cmake/*.cmake's keyword lists:
// every name here must be one the build takes.
const char* const kValuedKeywords[] = { "STYLE", "COLORS", "FONT_SIZES", "MAX_LAYOUT_PASSES",
                                        "REQUEST_NAMESPACE", "QUERY_NAMESPACE", "NAMESPACE", "REQUESTS",
                                        "QUERIES", "DIL", "ROUTES", "SQLITE", "LINKS", "DYNAMIC" };
const char* const kFlagKeywords[]   = { "REGEX", "AUDIO", "LINKS", "SHARE_IN", "DYNAMIC", "ACCESSIBILITY",
                                        "IMAGE_WEBP", "IMAGE_AVIF", "IMAGE_HEIC", "LINT", "SYSTEM_TRAY" };

template <size_t N>
bool listed(const char* const (&table)[N], const std::string& w)
{
    for (const char* k : table)
        if (w == k)
            return true;
    return false;
}

struct ConfigOverrides
{
    std::string              style;
    bool                     argb_colors = false;
    bool                     regex      = false;
    std::vector<std::string> requests, queries;
    std::string              request_ns, query_ns;
    bool                     set = false;
};

AppConfig read_app_config(const fs::path& cmake, const std::string& default_style)
{
    AppConfig cfg;
    cfg.style = default_style;
    std::string text;
    if (!read_text(cmake, text))
        return cfg;
    const std::string dir = cmake.parent_path().generic_u8string();

    std::map<std::string, std::vector<std::string>> vars;
    vars["CMAKE_CURRENT_SOURCE_DIR"] = { dir };
    vars["CMAKE_CURRENT_LIST_DIR"]   = { dir };
    vars["PROJECT_SOURCE_DIR"]       = { dir };
    vars["CMAKE_SOURCE_DIR"]         = { dir };

    // ${A} inside an argument: the variable's values, or nothing known (false).
    std::function<bool(const std::string&, std::vector<std::string>&)> expand =
        [&](const std::string& arg, std::vector<std::string>& out) -> bool {
        const size_t b = arg.find("${");
        if (b == std::string::npos)
        {
            std::string item;
            std::stringstream ss(arg);
            // A ;-separated list is several values.
            while (std::getline(ss, item, ';'))
                if (!item.empty())
                    out.push_back(item);
            return true;
        }
        const size_t e = arg.find('}', b);
        if (e == std::string::npos)
            return false;
        const auto it = vars.find(arg.substr(b + 2, e - b - 2));
        if (it == vars.end())
            return false;
        bool ok = true;
        for (const std::string& v : it->second)
        {
            std::vector<std::string> sub;
            ok = expand(arg.substr(0, b) + v + arg.substr(e + 1), sub) && ok;
            out.insert(out.end(), sub.begin(), sub.end());
        }
        return ok;
    };

    for (const CMakeCall& call : parse_cmake(text))
    {
        if (call.name == "set" && !call.args.empty())
        {
            // set(<var> <value>... [PARENT_SCOPE]) and set(<var> <value>...
            // CACHE <type> <doc> [FORCE]): the modifiers are not values.
            std::vector<std::string> vals;
            for (size_t k = 1; k < call.args.size(); ++k)
            {
                if (call.args[k] == "CACHE" || (call.args[k] == "PARENT_SCOPE" && k + 1 == call.args.size()))
                    break;
                expand(call.args[k], vals);
            }
            vars[call.args[0]] = vals;
        }
        else if (call.name == "list" && call.args.size() >= 3 && call.args[0] == "APPEND")
        {
            for (size_t k = 2; k < call.args.size(); ++k)
                expand(call.args[k], vars[call.args[1]]);
        }
        else if (call.name == "dil_app" || call.name == "dil_android_app" || call.name == "dil_add_ui")
        {
            if (cfg.found && call.name == "dil_add_ui")
                continue;
            cfg.found = true;
            cfg.cmake = cmake.generic_u8string();
            cfg.dir   = dir;

            std::string key;
            for (const std::string& a : call.args)
            {
                if (is_cmake_keyword(a))
                {
                    key = listed(kValuedKeywords, a) ? a : std::string();
                    if (!listed(kFlagKeywords, a))
                        continue;
                    if (a == "REGEX")
                        cfg.regex = true;
                    if (a == "AUDIO")
                        cfg.audio = true;
                    if (a == "LINKS" || a == "SHARE_IN")
                        cfg.inbound = true;
                    if (a == "DYNAMIC")
                        cfg.dynamic = true;
                    // dil_tray.cmake: controls/tray is looked in only with --module tray,
                    // so without this a tray app's SystemTrayIcon read as unknown.
                    if (a == "SYSTEM_TRAY")
                        cfg.tray = true;
                    if (a == "ACCESSIBILITY")
                        cfg.accessibility = true;
                    if (a == "LINT")
                        cfg.lint = true;
                    if (a == "IMAGE_WEBP" || a == "IMAGE_AVIF" || a == "IMAGE_HEIC")
                    {
                        std::string fmt = a.substr(6);
                        for (char& ch : fmt)
                            ch = (char)std::tolower((unsigned char)ch);
                        cfg.image_formats.push_back(fmt);
                    }
                    continue;
                }
                std::vector<std::string> vals;
                expand(a, vals);
                for (const std::string& v : vals)
                {
                    if (key == "STYLE")               cfg.style      = v;
                    else if (key == "COLORS")         cfg.argb_colors = v == "argb";
                    else if (key == "FONT_SIZES")     cfg.em_font_sizes = v == "em";
                    else if (key == "MAX_LAYOUT_PASSES") cfg.max_passes = std::atoi(v.c_str());
                    else if (key == "REQUEST_NAMESPACE") cfg.request_ns = v;
                    else if (key == "QUERY_NAMESPACE")   cfg.query_ns   = v;
                    else if (key == "NAMESPACE")         cfg.ns         = v;
                    else if (key == "SQLITE")            cfg.sqlite_system = v == "system";
                    else if (key == "LINKS")             cfg.links.push_back(v);
                    else if (key == "DYNAMIC")           cfg.dyn_components.push_back(v);
                    else if (key == "REQUESTS" || key == "QUERIES" || key == "DIL" || key == "ROUTES")
                    {
                        fs::path f = fs::u8path(v);
                        if (f.is_relative())
                            f = fs::u8path(dir) / f;
                        const std::string g = f.lexically_normal().generic_u8string();
                        (key == "REQUESTS" ? cfg.requests
                         : key == "QUERIES" ? cfg.queries
                         : key == "ROUTES"  ? cfg.routes
                                            : cfg.dil_files)
                            .push_back(g);
                    }
                }
            }
        }
    }
    return cfg;
}

//-----------------------------------------------------------------------------
// Parsed sources
//-----------------------------------------------------------------------------

struct Parsed
{
    std::shared_ptr<File> ast;
    Text                  text;
    std::string           path;
    int                   stamp = -1;   // version of an open document, or a hash of the disk's mtime
    unsigned              edits = 0;    // ...and the server's own change count (Doc::edits)
    bool                  live  = false;   // an open document's text, not the disk's
    bool                  clean = false;   // parsed without an error
    std::vector<std::string> imports;   // resolved paths
};


//-----------------------------------------------------------------------------
// What DIL knows by name, for completion and hover
//-----------------------------------------------------------------------------

// A built-in namespace: hover says `detail`; after `Name.` completion offers
// `members` (space-separated), or -- when there are none listed -- what the
// schema knows under `Name.` (an attached type). One table for both, so they
// cannot drift (dilc review 2026-10-19).
struct Builtin
{
    const char* name;
    const char* detail;
    const char* members;
};

const Builtin kNamespaces[] = {
    { "Math", "namespace", "min max abs floor ceil round trunc sqrt pow sin cos atan2 PI" },
    { "Dil", "namespace; Dil.platform: os isDesktop isMobile name version productType apiLevel deviceModel deviceManufacturer arch hostName machineId", "rgba hsla darker lighter tint alpha point size rect formatDate callLater btoa atob platform" },
    { "Toast", "Toast.show(text[, Toast.Long])", "show Short Long" },
    { "SystemToast", "SystemToast.show(text[, SystemToast.Long]): the system's own toast", "show Short Long" },
    { "Notification", "system notifications", "show schedule scheduleIn cancel cancelAll requestPermission "
                                              "permitted lastTap tapCount" },
    { "Work", "background work", "schedule schedulePeriodic cancel download systemDownload cancelDownload" },
    { "Screen", "the display: width height dpi scale fontScale orientation ...", "" },
    { "Application", "the app: state, active, ...", "" },
    { "Clipboard", "text", "" },
    { "Platform", "vibrate, setFullScreen, setKeepAwake, requestPermission ...", "" },
    { "Settings", "persistent settings", "" },
    { "console", "namespace", "log warn error info debug" },
    { "Date", "Date.now() ...", "" },
    { "Calendar", "calendar helpers", "" },
    { "String", "String(x), String.fromCharCode, String.fromCodePoint", "" },
    { "Number", "Number(x), Number.fromLocaleString", "" },
    { "Window", "the window: visibility ...", "" },
    { "Material", "attached: theme accent primary foreground background", "" },
    { "Layout", "attached: fillWidth fillHeight alignment margins ...", "" },
    { "Component", "attached", "onCompleted onDestruction" },
    { "Keys", "Keys.onPressed ...", "" },
    { "Accessible", "attached: name description role ...", "" },
    { "ToolTip", "attached: text visible delay timeout", "" },
    { "Theme", "the theme global", "" },
};

// What hover shows for a namespace: its detail and the members it lists.
std::string namespace_detail(const Builtin& b)
{
    std::string d = b.detail;
    if (b.members && *b.members)
        d += std::string(": ") + b.members;
    return d;
}

const char* const kStatementKeywords[] = { "let", "var", "const", "if", "else", "for", "while", "switch",
                                           "case", "default", "return", "break", "continue", "true", "false",
                                           "null" };

const char* const kMemberKeywords[] = { "id", "property", "readonly property", "required property",
                                        "persist property", "default property", "property alias",
                                        "property function", "function", "signal", "callback", "slot",
                                        "enum", "animate", "states", "for", "if", "Component.onCompleted",
                                        "Component.onDestruction" };

const char* const kTopKeywords[] = { "import", "enum", "struct", "global", "native", "native type",
                                     "native object", "native element", "native struct" };

const char* const kTypeNames[] = { "int", "real", "bool", "string", "color", "list", "map", "model",
                                   "table", "tree", "point", "size", "rect", "font", "image", "url",
                                   "var" };

const char* const kCommonHandlers[] = { "onClicked", "onPressed", "onReleased", "onDoubleClicked",
                                        "onTextChanged", "onTextEdited", "onAccepted", "onEditingFinished",
                                        "onToggled", "onCheckedChanged", "onActivated", "onValueChanged",
                                        "onMoved", "onTriggered", "onOpened", "onClosed", "onAboutToShow",
                                        "onVisibleChanged", "onWidthChanged", "onHeightChanged",
                                        "onCurrentIndexChanged", "onCountChanged", "onFinished",
                                        "onStarted", "onStopped", "onBackPressed", "onSuspended",
                                        "onDrop", "onEntered", "onExited", "onPositionChanged" };

//-----------------------------------------------------------------------------
// The server
//-----------------------------------------------------------------------------

using ConfigCache = std::map<std::string, std::pair<fs::file_time_type, AppConfig>>;

// The nearest CMakeLists.txt above `path` that calls dil_app(), read.
AppConfig discover_config(const std::string& path, const std::string& default_style, ConfigCache* cache)
{
    std::error_code ec;
    ConfigCache     local;
    ConfigCache&    cc  = cache ? *cache : local;
    fs::path        dir = fs::u8path(path).parent_path();
    for (int depth = 0; depth < 12 && !dir.empty(); ++depth)
    {
        const fs::path cm = dir / "CMakeLists.txt";
        if (fs::exists(cm, ec))
        {
            const fs::file_time_type mt = fs::last_write_time(cm, ec);
            const std::string        k  = cm.generic_u8string();
            auto                     it = cc.find(k);
            if (it == cc.end() || it->second.first != mt)
                it = cc.insert_or_assign(k, std::make_pair(mt, read_app_config(cm, default_style))).first;
            if (it->second.second.found)
                return it->second.second;
        }
        const fs::path up = dir.parent_path();
        if (up == dir)
            break;
        dir = up;
    }
    AppConfig none;
    none.style = default_style;
    return none;
}

// The argument list for `dilc --check` on one file, against the app's own options.
std::vector<std::string> build_check_args(const LspOptions& opt_, const std::string& dilc_, const std::string& path,
                                          const AppConfig& cfg, const ConfigOverrides& ov)
{
    // Not mirrored, on purpose: `--namespace` (dil_add_ui) and `--dyn <Name>`
    // (DYNAMIC, dil_dynamic.cmake) only change what is emitted, never what
    // --check accepts -- the day sema reads `dyn_components` or the namespace,
    // pass cfg.ns / cfg.dyn_components here. `--hlsl-fxc`, `--spirv-embed` and
    // `--msl-embed` depend on the build's target, which the editor cannot know
    // (zed/README.md says so).
    const std::string ext = ext_of(path);
        std::vector<std::string> args = { dilc_, "--check", path };
        if (ext == ".dil" && (opt_.lint || cfg.lint))
            args.push_back("--lint");
        if (ext == ".dil")
        {
            if (!opt_.controls_dir.empty())
            {
                args.push_back("--controls");
                args.push_back(opt_.controls_dir);
            }
            args.push_back("--style");
            args.push_back(ov.set && !ov.style.empty() ? ov.style : cfg.style);
            if (cfg.regex || ov.regex)
                args.push_back("--regex");
            if (cfg.audio)
            {
                args.push_back("--module");
                args.push_back("audio");
            }
            if (cfg.inbound)
            {
                args.push_back("--module");
                args.push_back("inbound");
            }
            if (cfg.dynamic)
            {
                args.push_back("--module");
                args.push_back("dynamic");
            }
            if (cfg.tray)
            {
                args.push_back("--module");
                args.push_back("tray");
            }
            if (cfg.argb_colors || ov.argb_colors)
                args.push_back("--argb-colors");
            if (cfg.em_font_sizes)
                args.push_back("--em-font-sizes");
            // A file in no app is checked whole; an app's, as its build reads it.
            if (cfg.accessibility || !cfg.found)
                args.push_back("--accessibility");
            if (cfg.max_passes > 0)
            {
                args.push_back("--max-layout-passes");
                args.push_back(std::to_string(cfg.max_passes));
            }
            for (const std::string& r : cfg.routes)
            {
                args.push_back("--routes");
                args.push_back(r);
            }
            if (!cfg.image_formats.empty())
            {
                std::string list;
                for (const std::string& f : cfg.image_formats)
                    list += (list.empty() ? "" : ",") + f;
                args.push_back("--image-formats");
                args.push_back(list);
            }
            const auto& reqs = ov.set && !ov.requests.empty() ? ov.requests : cfg.requests;
            for (const std::string& r : reqs)
            {
                args.push_back("--requests");
                args.push_back(r);
            }
            if (!reqs.empty())
            {
                args.push_back("--request-namespace");
                args.push_back(!ov.request_ns.empty() ? ov.request_ns : cfg.request_ns.empty() ? "req" : cfg.request_ns);
            }
            const auto& qrys = ov.set && !ov.queries.empty() ? ov.queries : cfg.queries;
            for (const std::string& q : qrys)
            {
                args.push_back("--queries");
                args.push_back(q);
            }
            if (!qrys.empty())
            {
                args.push_back("--query-namespace");
                args.push_back(!ov.query_ns.empty() ? ov.query_ns : cfg.query_ns.empty() ? "qry" : cfg.query_ns);
                // dil_add_ui(): a screen of an app on Android's own SQLite has
                // its Query elements checked against 3.22 (dil/CMakeLists.txt,
                // `if(DIL_SQLITE_MODE STREQUAL "system")` after the --queries).
                if (cfg.sqlite_system)
                {
                    args.push_back("--sqlite");
                    args.push_back("android");
                }
            }
        }
        else if (ext == ".qry")
        {
            // dil_add_queries(): every .qry of a SQLITE system app (dilc review 2026-10-19, L-3).
            if (cfg.sqlite_system)
            {
                args.push_back("--sqlite");
                args.push_back("android");
            }
            const auto& qrys = ov.set && !ov.queries.empty() ? ov.queries : cfg.queries;
            for (const std::string& q : qrys)
                if (path_key(q) != path_key(path))
                {
                    args.push_back("--with");
                    args.push_back(q);
                }
        }
        else if (ext == ".nav")
        {
            // dil_add_ui()'s .nav step: `dilc x.nav -o gen --namespace ns [--links a,b]`.
            args.push_back("--namespace");
            args.push_back(cfg.ns.empty() ? "ui" : cfg.ns);
            if (!cfg.links.empty())
            {
                std::string csv;
                for (const std::string& l : cfg.links)
                    csv += (csv.empty() ? "" : ",") + l;
                args.push_back("--links");
                args.push_back(csv);
            }
        }

    return args;
}

struct Doc
{
    std::string uri;
    std::string path;
    Text        text;
    int         version = 0;
    unsigned    edits   = 0;   // the server's own count of changes, for a check's staleness
};

struct FileDiag
{
    int         line = 1, col = 1;   // dilc's, 1-based
    bool        warning = false;
    std::string msg;
};

struct SymRef
{
    std::string path;
    int         line = 0, col = 0;   // 1-based, dilc's
    std::string detail;              // signature, for hover
    std::string kind;                // component, property, function, signal, enum, ...
    std::string container;
    bool        ok = false;
};

// The innermost blocks around an offset, read from the text.
struct Frame
{
    // Foreign: `native { }` (C++) and a ShaderEffect's `fragment { }` /
    // `vertex { }` (GLSL) -- not DIL, nothing to complete or hover.
    enum class K { Element, Group, Function, Handler, Stmt, Decl, Foreign, Other };
    K           kind = K::Other;
    std::string elem;        // Element: its type (a component's base)
    std::string comp;        // Element at file level: the component's name
    size_t      open = 0;    // offset of the '{'
};

class Server
{
public:
    explicit Server(const LspOptions& o) : opt_(o) {}

    int run();

private:
    LspOptions opt_;

    //--- transport ------------------------------------------------------------
    // What the reader thread shares with the main one. Held by a shared_ptr
    // both sides own: at exit the reader is detached while it may still be in
    // fgetc, and it must not touch a Server that has gone (dilc review
    // 2026-10-19, L-20).
    struct Inbox
    {
        std::mutex              mu;
        std::condition_variable cv;
        std::deque<std::string> bodies;
        std::deque<std::string> problems;   // framing errors, logged by the main thread
        bool                    eof = false;
    };
    std::shared_ptr<Inbox> in_ = std::make_shared<Inbox>();

    std::mutex out_mu_;

    void send(const Json& j)
    {
        std::string body;
        write_json(body, j);
        std::lock_guard<std::mutex> lock(out_mu_);
        std::string header = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
        std::fwrite(header.data(), 1, header.size(), stdout);
        std::fwrite(body.data(), 1, body.size(), stdout);
        std::fflush(stdout);
    }

    void respond(const Json& id, Json result)
    {
        Json r = Json::Obj();
        r.set("jsonrpc", Json::Str("2.0")).set("id", id).set("result", std::move(result));
        send(r);
    }

    void respond_error(const Json& id, int code, const std::string& msg)
    {
        Json e = Json::Obj();
        e.set("code", Json::Num(code)).set("message", Json::Str(msg));
        Json r = Json::Obj();
        r.set("jsonrpc", Json::Str("2.0")).set("id", id).set("error", e);
        send(r);
    }

    void notify(const std::string& method, Json params)
    {
        Json r = Json::Obj();
        r.set("jsonrpc", Json::Str("2.0")).set("method", Json::Str(method)).set("params", std::move(params));
        send(r);
    }

    void log(const std::string& text)
    {
        Json p = Json::Obj();
        p.set("type", Json::Num(4)).set("message", Json::Str(text));
        notify("window/logMessage", p);
    }

    // The largest message body taken. An LSP message is a document at most;
    // a bigger (or negative, or unreadable) Content-Length is a framing error:
    // the header is dropped, said in the log, and reading goes on with the
    // next one -- `std::string body(length)` threw on the reader thread and
    // terminated the server (dilc review 2026-10-19, L-6).
    static constexpr size_t kMaxBody = 256u << 20;

    static void reader(std::shared_ptr<Inbox> in)
    {
#ifdef _WIN32
        _setmode(_fileno(stdin), _O_BINARY);
#endif
        const auto finish = [&] {
            std::lock_guard<std::mutex> lock(in->mu);
            in->eof = true;
            in->cv.notify_all();
        };
        const auto problem = [&](const std::string& what) {
            std::lock_guard<std::mutex> lock(in->mu);
            in->problems.push_back(what);
            in->cv.notify_all();
        };
        for (;;)
        {
            std::string line;
            size_t      length = 0;
            bool        got    = false;
            bool        bad    = false;
            for (;;)
            {
                line.clear();
                int c;
                while ((c = std::fgetc(stdin)) != EOF && c != '\n')
                {
                    if (line.size() < 4096)   // a header line, not a place to store megabytes
                        line.push_back((char)c);
                }
                if (c == EOF && line.empty())
                    return finish();
                if (!line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.empty())
                    break;
                if (lower(line).compare(0, 15, "content-length:") == 0)
                {
                    size_t p = 15;
                    while (p < line.size() && (line[p] == ' ' || line[p] == '\t'))
                        ++p;
                    size_t v  = 0;
                    bool   ok = p < line.size() && std::isdigit((unsigned char)line[p]);
                    for (; ok && p < line.size() && std::isdigit((unsigned char)line[p]); ++p)
                    {
                        v = v * 10 + (size_t)(line[p] - '0');
                        if (v > kMaxBody)
                            ok = false;
                    }
                    while (ok && p < line.size() && (line[p] == ' ' || line[p] == '\t'))
                        ++p;
                    ok = ok && p == line.size();
                    if (ok)
                    {
                        length = v;
                        got    = true;
                    }
                    else
                        bad = true;
                }
            }
            if (bad && !got)
            {
                problem("dilc --lsp: a message header with a Content-Length that is not a size up to " +
                        std::to_string(kMaxBody >> 20) + " MB was dropped");
                continue;
            }
            if (!got)
                continue;
            std::string body;
            try
            {
                body.assign(length, '\0');
            }
            catch (const std::exception&)
            {
                problem("dilc --lsp: no memory for a " + std::to_string(length) + "-byte message");
                continue;
            }
            size_t read = 0;
            while (read < length)
            {
                const size_t k = std::fread(&body[read], 1, length - read, stdin);
                if (k == 0)
                    break;
                read += k;
            }
            if (read < length)
                return finish();
            std::lock_guard<std::mutex> lock(in->mu);
            in->bodies.push_back(std::move(body));
            in->cv.notify_all();
        }
    }

    //--- documents and settings -----------------------------------------------
    std::mutex                  mu_;   // docs_, pending_, results_, overrides_
    std::map<std::string, Doc>  docs_; // by path_key
    std::vector<std::string>    roots_;
    ConfigOverrides             overrides_;
    std::string                 dilc_;

    Doc* doc_for_uri(const std::string& uri)
    {
        const auto it = docs_.find(path_key(uri_to_path(uri)));
        return it == docs_.end() ? nullptr : &it->second;
    }

    //--- diagnostics ----------------------------------------------------------
    std::condition_variable                                  work_cv_;
    std::map<std::string, std::chrono::steady_clock::time_point> pending_;   // path_key -> due
    std::map<std::string, std::map<std::string, std::vector<FileDiag>>> results_;   // target -> file -> diags
    std::map<std::string, std::string>                       uri_of_;                // path_key -> uri
    // What the client was last told, per path_key: the URI and the list. A
    // publish goes out only for a file whose list (or URI) changed, and for the
    // file just checked (dilc review 2026-10-19: one edit had every open file
    // re-sent, 1,600 notifications with 40 tabs).
    struct Sent
    {
        std::string           uri;
        std::vector<FileDiag> diags;
    };
    std::map<std::string, Sent>                              sent_;                  // publish_mu_
    bool                                                     stop_ = false;
    // Exit: whatever `dilc --check` child is running is killed, so the join
    // on the worker cannot wait on it (dilc review pass 2, 2026-10-18).
    std::atomic<bool>                                        kill_child_{ false };

    std::map<std::string, std::pair<fs::file_time_type, AppConfig>> config_cache_;

    std::mutex cfg_mu_;
    std::mutex publish_mu_;   // publish_all(), whole: snapshot and notifications in one order   // config_cache_: the main thread and the worker both ask

    AppConfig config_for(const std::string& path)
    {
        std::lock_guard<std::mutex> cfg_lock(cfg_mu_);
        return discover_config(path, opt_.default_style, &config_cache_);
    }

    static std::string tmp_dir()
    {
        std::error_code ec;
#ifdef _WIN32
        const unsigned long pid = GetCurrentProcessId();
#else
        const unsigned long pid = (unsigned long)getpid();
#endif
        const fs::path d = fs::temp_directory_path(ec) / ("dilc-lsp-" + std::to_string(pid));
        fs::create_directories(d, ec);
        return d.generic_u8string();
    }

    // Whether a process with this id is running (a reused id counts as alive:
    // its directory is then left for a later sweep).
    static bool pid_alive(unsigned long pid)
    {
#ifdef _WIN32
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)pid);
        if (!h)
            return GetLastError() == ERROR_ACCESS_DENIED;   // exists, someone else's
        DWORD code = 0;
        const bool running = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
        CloseHandle(h);
        return running;
#else
        return ::kill((pid_t)pid, 0) == 0 || errno == EPERM;
#endif
    }

    // %TEMP%/dilc-lsp-<pid> directories of servers that died without their
    // clean exit (an editor crash): removed at start-up, so TEMP does not
    // collect one per crash (dilc review 2026-10-19).
    static void sweep_stale_tmp_dirs()
    {
        std::error_code ec;
        const fs::path  tmp = fs::temp_directory_path(ec);
        if (ec)
            return;
        std::vector<fs::path> dead;
        for (const auto& e : fs::directory_iterator(tmp, ec))
        {
            const std::string n = e.path().filename().generic_u8string();
            if (n.compare(0, 9, "dilc-lsp-") != 0 || n.size() == 9 ||
                n.find_first_not_of("0123456789", 9) != std::string::npos || n.size() > 19)
                continue;
            std::error_code ec2;
            if (!e.is_directory(ec2))
                continue;
            const unsigned long pid = std::strtoul(n.c_str() + 9, nullptr, 10);
            if (!pid_alive(pid))
                dead.push_back(e.path());
        }
        for (const fs::path& d : dead)
        {
            std::error_code ec3;
            fs::remove_all(d, ec3);
        }
    }

    // Runs `dilc --check` for one file and files what it prints under it.
    void check(const std::string& key)
    {
        std::string path;
        unsigned    edits = 0;
        std::vector<std::pair<std::string, std::string>> dirty;   // path, text
        {
            std::lock_guard<std::mutex> lock(mu_);
            const auto it = docs_.find(key);
            if (it == docs_.end())
                return;
            path  = it->second.path;
            edits = it->second.edits;
            // Unsaved buffers are what an import should read, not the disk.
            for (const auto& kv : docs_)
            {
                std::string disk;
                if (!read_text(fs::u8path(kv.second.path), disk) || disk != kv.second.text.s)
                    dirty.emplace_back(kv.second.path, kv.second.text.s);
            }
        }

        const std::string ext = ext_of(path);
        if (ext != ".dil" && ext != ".req" && ext != ".qry" && ext != ".nav")
            return;

        ConfigOverrides ov;
        {
            std::lock_guard<std::mutex> lock(mu_);
            ov = overrides_;
        }
        const AppConfig cfg = config_for(path);

        std::vector<std::string> args = build_check_args(opt_, dilc_, path, cfg, ov);

        const std::string tmp = tmp_dir();
        int               n   = 0;
        for (const auto& d : dirty)
        {
            const std::string t = tmp + "/" + std::to_string(n++) + ".txt";
            std::ofstream     out(fs::u8path(t), std::ios::binary);
            out << d.second;
            args.push_back("--overlay");
            args.push_back(d.first);
            args.push_back(t);
        }

        std::string output;
        int         code      = 0;
        bool        timed_out = false;
        if (!run_process(args, output, code, check_deadline_ms(), &kill_child_, &timed_out))
        {
            log("dilc: could not run " + dilc_);
            return;
        }
        if (kill_child_.load())
            return;   // shutting down: nothing left to publish to

        std::map<std::string, std::vector<FileDiag>> byfile;
        std::stringstream                            lines(output);
        std::string                                  line;
        bool                                         parsed_any = false;
        std::vector<FileDiag>*                       last_list  = nullptr;   // the diagnostic a continuation joins
        while (std::getline(lines, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            std::string file, msg;
            FileDiag    d;
            if (!parse_diag_line(line, file, d))
            {
                // The lines after a message that are not one themselves belong
                // to it: a .qry error's `    in the form: ...`, fxc's refusal
                // (dilc review 2026-10-19, L-17). Not dilc's own summary lines.
                if (last_list && !last_list->empty() && !trim(line).empty() && line.compare(0, 6, "dilc: ") != 0)
                    last_list->back().msg += "\n" + line;
                continue;
            }
            parsed_any = true;
            auto& list = byfile[path_key(file)];
            list.push_back(d);
            last_list = &list;
            uri_note(file);
        }
        // A child that died (fail-fast, stack overflow, a signal) said nothing
        // or not all it had to say: the file must not look clean (dilc review
        // 2026-10-19, L-5).
#ifdef _WIN32
        const bool crashed = !timed_out && (unsigned)code >= 0xC0000000u;
#else
        const bool crashed = !timed_out && code == -1;
#endif
        std::string out_trimmed = trim(output);
        if (timed_out)
        {
            // The check was killed at the deadline: one diagnostic at the top
            // says so, and the worker goes on serving the other files.
            FileDiag d;
            d.msg = "dilc --check did not finish in " +
                    std::to_string((check_deadline_ms() + 999) / 1000) +
                    " s and was stopped; diagnostics here are incomplete (edit or save to try again)";
            byfile[key].push_back(d);
        }
        else if (code != 0 && (crashed || out_trimmed.empty()))
        {
            // What the last good check said stays, under a line that says this
            // one failed: an empty list would read as "clean".
            char num[32];
            if (crashed)
                std::snprintf(num, sizeof(num), "0x%08X", (unsigned)code);
            else
                std::snprintf(num, sizeof(num), "%d", code);
            {
                std::lock_guard<std::mutex> lock(mu_);
                const auto prev = results_.find(key);
                if (prev != results_.end())
                    for (const auto& f : prev->second)
                    {
                        auto& v = byfile[f.first];
                        for (const FileDiag& pd : f.second)
                            if (pd.msg.compare(0, 13, "dilc --check ") != 0)
                                v.push_back(pd);
                    }
            }
            FileDiag d;
            d.msg = std::string("dilc --check ") + (crashed ? "crashed" : "failed") + " (exit code " + num + ")" +
                    (out_trimmed.empty() ? " without a message" : "") +
                    "; the diagnostics shown are from the last check that finished (edit or save to try again)";
            auto& v = byfile[key];
            v.insert(v.begin(), d);
        }
        else if (!parsed_any && code != 0 && !output.empty())
        {
            // dilc failed without a position (a file it could not read, a bad
            // option): show it on line 1, less the absolute path prefix and
            // the line ending it was printed with (dilc review pass 2,
            // 2026-10-18).
            std::string msg = output.substr(0, 400);
            while (!msg.empty() && std::isspace((unsigned char)msg.back()))
                msg.pop_back();
            const size_t nl = msg.find('\n');
            const size_t at = msg.find(": error: ");
            if (at != std::string::npos && (nl == std::string::npos || at < nl))
                msg.erase(0, at + 9);
            FileDiag d;
            d.msg = msg;
            byfile[key].push_back(d);
        }

        // A file that was checked and is clean says so, rather than saying nothing.
        byfile[key];

        {
            std::lock_guard<std::mutex> lock(mu_);
            // Closed while dilc ran: its diagnostics went with it. Edited while
            // dilc ran: this answers the old text, and the check the edit
            // scheduled will answer the new one.
            const auto it = docs_.find(key);
            if (it == docs_.end() || (it->second.edits != edits && pending_.count(key)))
                return;
            results_[key] = byfile;
        }
        publish_all(key);
    }

    void uri_note(const std::string& file)
    {
        std::lock_guard<std::mutex> lock(mu_);
        const std::string           k = path_key(file);
        // The on-disk spelling, not the import's: `../LIB/Widget.dil` is
        // lib/widget.dil to the editor (dilc review 2026-10-19, L-7).
        if (!uri_of_.count(k))
            uri_of_[k] = path_to_uri(disk_spelling(file));
    }

    // `path:line:col: error: message`, a Windows drive letter's colon included.
    static bool parse_diag_line(const std::string& line, std::string& file, FileDiag& d)
    {
        // Find ":<digits>:<digits>: (error|warning): " scanning from the right of the drive colon.
        for (size_t i = 0; i < line.size(); ++i)
        {
            if (line[i] != ':' || i + 1 >= line.size() || !std::isdigit((unsigned char)line[i + 1]))
                continue;
            size_t j = i + 1;
            while (j < line.size() && std::isdigit((unsigned char)line[j]))
                ++j;
            if (j >= line.size() || line[j] != ':')
                continue;
            const int ln = std::atoi(line.substr(i + 1, j - i - 1).c_str());
            size_t    k  = j + 1;
            size_t    m  = k;
            while (m < line.size() && std::isdigit((unsigned char)line[m]))
                ++m;
            if (m == k || m + 1 >= line.size() || line[m] != ':')
                continue;
            const int cl = std::atoi(line.substr(k, m - k).c_str());
            size_t    r  = m + 1;
            while (r < line.size() && line[r] == ' ')
                ++r;
            const bool err  = line.compare(r, 6, "error:") == 0;
            const bool warn = line.compare(r, 8, "warning:") == 0;
            if (!err && !warn)
                continue;
            r += err ? 6 : 8;
            while (r < line.size() && line[r] == ' ')
                ++r;
            file    = line.substr(0, i);
            d.line  = std::max(1, ln);
            d.col   = std::max(1, cl);
            d.warning = warn;
            d.msg   = line.substr(r);
            return true;
        }
        // `path: warning: message` with no position -- `.dillint: ...` (a
        // misspelt rule) and the like: on the file's first line, so a mistake
        // in the lint configuration is not silent (dilc review 2026-10-19).
        for (const char* tag : { ": warning: ", ": error: " })
        {
            const size_t at = line.find(tag);
            if (at == std::string::npos || at == 0)
                continue;
            const std::string f   = line.substr(0, at);
            const std::string ext = ext_of(f);
            if (ext != ".dil" && ext != ".req" && ext != ".qry" && ext != ".nav")
                continue;
            file      = f;
            d.line    = 1;
            d.col     = 1;
            d.warning = tag[2] == 'w';
            d.msg     = line.substr(at + std::strlen(tag));
            return true;
        }
        return false;
    }

    // Everything the checks have found, one publishDiagnostics per file: a file
    // may hear from several checks (an import's error appears in every screen
    // that imports it), and a file that no longer has any is told so once.
    static bool same_diags(const std::vector<FileDiag>& a, const std::vector<FileDiag>& b)
    {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (a[i].line != b[i].line || a[i].col != b[i].col || a[i].warning != b[i].warning || a[i].msg != b[i].msg)
                return false;
        return true;
    }

    // `checked`: the file whose check just ended; it is published whatever,
    // so the editor hears "clean" for it.
    void publish_all(const std::string& checked = std::string())
    {
        // The worker and the main thread (didClose) both publish: one at a
        // time, so the last snapshot taken is the last one sent.
        std::lock_guard<std::mutex> publishing(publish_mu_);
        std::map<std::string, std::vector<FileDiag>> merged;
        std::map<std::string, std::string>           uris;
        std::map<std::string, Text>                  texts;
        std::vector<std::string>                     stale_uris;   // a file's earlier URI, told it is clean
        {
            std::lock_guard<std::mutex> lock(mu_);
            for (const auto& target : results_)
                for (const auto& f : target.second)
                {
                    auto& v = merged[f.first];
                    for (const FileDiag& d : f.second)
                    {
                        bool dup = false;
                        for (const FileDiag& e : v)
                            dup = dup || (e.line == d.line && e.col == d.col && e.msg == d.msg);
                        if (!dup)
                            v.push_back(d);
                    }
                }
            std::map<std::string, std::string> all;   // every file to consider -> its URI now
            for (const auto& kv : merged)
                all[kv.first] = uri_of_.count(kv.first) ? uri_of_[kv.first] : path_to_uri(kv.first);
            for (const auto& kv : sent_)
                if (!merged.count(kv.first))
                    all[kv.first] = uri_of_.count(kv.first) ? uri_of_[kv.first] : path_to_uri(kv.first);
            if (!checked.empty() && !all.count(checked))
                all[checked] = uri_of_.count(checked) ? uri_of_[checked] : path_to_uri(checked);
            static const std::vector<FileDiag> kNone;
            for (const auto& kv : all)
            {
                const auto  m   = merged.find(kv.first);
                const auto& now = m != merged.end() ? m->second : kNone;
                const auto  s   = sent_.find(kv.first);
                bool        go  = kv.first == checked;
                if (s == sent_.end())
                    go = go || !now.empty();
                else
                {
                    go = go || s->second.uri != kv.second || !same_diags(s->second.diags, now);
                    // The file is known by another URI now (the editor opened
                    // it): the old one must not keep its problems.
                    if (s->second.uri != kv.second && !s->second.diags.empty())
                        stale_uris.push_back(s->second.uri);
                }
                if (!go)
                    continue;
                uris[kv.first] = kv.second;
                if (now.empty())
                    sent_.erase(kv.first);
                else
                    sent_[kv.first] = Sent{ kv.second, now };
                const auto it = docs_.find(kv.first);
                if (it != docs_.end())
                    texts[kv.first] = it->second.text;
            }
        }
        for (const auto& kv : uris)
            if (!texts.count(kv.first))
            {
                std::string disk;
                if (read_text(fs::u8path(kv.first), disk))
                    texts[kv.first].set(disk);
                else
                    texts[kv.first].set("");
            }

        for (const std::string& u : stale_uris)
        {
            Json p = Json::Obj();
            p.set("uri", Json::Str(u)).set("diagnostics", Json::Arr());
            notify("textDocument/publishDiagnostics", p);
        }
        for (const auto& kv : uris)
        {
            Json arr = Json::Arr();
            const auto it = merged.find(kv.first);
            if (it != merged.end())
            {
                const Text& t = texts[kv.first];
                for (const FileDiag& d : it->second)
                {
                    const size_t from = t.offset_of(Loc{ d.line, d.col });
                    const size_t to   = std::max(from + 1, token_end(t.s, from));
                    Json         j    = Json::Obj();
                    j.set("range", make_range(t, from, std::min(to, t.s.size())))
                        .set("severity", Json::Num(d.warning ? 2 : 1))
                        .set("source", Json::Str("dilc"))
                        .set("message", Json::Str(d.msg));
                    arr.push(j);
                }
            }
            Json p = Json::Obj();
            p.set("uri", Json::Str(kv.second)).set("diagnostics", arr);
            notify("textDocument/publishDiagnostics", p);
        }
    }

    void schedule(const std::string& key, int delay_ms)
    {
        std::lock_guard<std::mutex> lock(mu_);
        pending_[key] = std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms);
        work_cv_.notify_all();
    }

    void worker()
    {
        for (;;)
        {
            std::string key;
            {
                std::unique_lock<std::mutex> lock(mu_);
                for (;;)
                {
                    if (stop_)
                        return;
                    if (pending_.empty())
                    {
                        work_cv_.wait(lock);
                        continue;
                    }
                    auto due = pending_.begin();
                    for (auto it = pending_.begin(); it != pending_.end(); ++it)
                        if (it->second < due->second)
                            due = it;
                    if (due->second <= std::chrono::steady_clock::now())
                    {
                        key = due->first;
                        pending_.erase(due);
                        break;
                    }
                    work_cv_.wait_until(lock, due->second);
                }
            }
            try
            {
                check(key);
            }
            catch (const std::exception& e)
            {
                log(std::string("dilc --lsp: check failed: ") + e.what());
            }
        }
    }

    //--- parsed sources -------------------------------------------------------
    std::map<std::string, Parsed> parsed_;   // by path_key; main thread only

    // Where the last workspace/symbol scan stopped; main thread only.
    size_t wsym_cursor_ = 0;

    const Parsed* parsed(const std::string& path)
    {
        const std::string key = path_key(path);
        int               stamp = -1;
        unsigned          edits = 0;
        const std::string* live = nullptr;
        std::string        text;
        {
            std::lock_guard<std::mutex> lock(mu_);
            const auto it = docs_.find(key);
            if (it != docs_.end())
            {
                stamp = it->second.version;
                edits = it->second.edits;
                text  = it->second.text.s;
                live  = &text;
            }
        }
        std::error_code ec;
        if (!live)
        {
            const auto mt = fs::last_write_time(fs::u8path(path), ec);
            if (ec)
                return nullptr;
            stamp = (int)(mt.time_since_epoch().count() / 1000 % 2000000000);
        }
        auto it = parsed_.find(key);
        // A version alone does not say the text is the same: a client that
        // sends no version, or one number twice, edited it all the same
        // (dilc review 2026-10-19, L-10).
        if (it != parsed_.end() && it->second.stamp == stamp && it->second.edits == edits &&
            it->second.live == (live != nullptr))
            return &it->second;

        if (!live && !read_text(fs::u8path(path), text))
            return nullptr;

        Parsed p;
        p.path  = path;
        p.stamp = stamp;
        p.edits = edits;
        p.live  = live != nullptr;
        p.text.set(text);
        if (ext_of(path) == ".dil")
        {
            try
            {
                Diags                    d(path);
                const std::vector<Token> toks = lex(text, d);
                p.ast   = std::make_shared<File>(parse(toks, d));
                p.clean = !d.failed();
            }
            catch (...)
            {
                p.ast = std::make_shared<File>();
            }
            for (const ImportDecl& imp : p.ast->imports)
                p.imports.push_back((fs::u8path(path).parent_path() / fs::u8path(imp.path)).lexically_normal().generic_u8string());
        }
        it = parsed_.insert_or_assign(key, std::move(p)).first;
        return &it->second;
    }

    // The last parse that had something in it: a file mid-edit may not parse,
    // and its symbols should not vanish while it is typed.
    std::map<std::string, std::shared_ptr<File>> last_good_;

    std::shared_ptr<File> ast_of(const Parsed* p)
    {
        if (!p || !p->ast)
            return nullptr;
        const std::string key = path_key(p->path);
        if (p->clean)
            last_clean_[key] = p->ast;
        if (!p->ast->components.empty() || !p->ast->enums.empty() || !p->ast->structs.empty() ||
            !p->ast->globals.empty() || !p->ast->native_types.empty() || !p->ast->native_elements.empty())
        {
            last_good_[key] = p->ast;
            return p->ast;
        }
        const auto it = last_good_.find(key);
        return it != last_good_.end() ? it->second : p->ast;
    }

    // The last parse WITHOUT an error: the parser's recovery after a half-typed
    // `x: btn.` drops the rest of the block, ids and all, and completion on
    // that very line wants them (dilc review 2026-10-19).
    std::map<std::string, std::shared_ptr<File>> last_clean_;

    std::shared_ptr<File> clean_ast_of(const Parsed* p)
    {
        std::shared_ptr<File> f = ast_of(p);
        if (!p || p->clean)
            return f;
        const auto it = last_clean_.find(path_key(p->path));
        return it != last_clean_.end() ? it->second : f;
    }

    //--- the app's controls and schema -----------------------------------------
    std::map<std::string, std::string>           control_files_;   // Name -> path, per style
    std::string                                  control_style_;
    std::map<std::string, std::set<std::string>> schema_;          // kind -> property names
    bool                                         schema_loaded_ = false;

    void load_schema()
    {
        if (schema_loaded_)
            return;
        schema_loaded_ = true;
        std::ostringstream ss;
        try
        {
            dump_schema(ss);
        }
        catch (...)
        {
        }
        std::stringstream in(ss.str());
        std::string       line;
        while (std::getline(in, line))
        {
            const size_t sp = line.find(' ');
            if (sp == std::string::npos)
                continue;
            schema_[line.substr(0, sp)].insert(line.substr(sp + 1));
        }
    }

    void load_controls(const std::string& style)
    {
        if (control_style_ == style && !control_files_.empty())
            return;
        control_style_ = style;
        control_files_.clear();
        std::error_code ec;
        // (the style, the styles it stands on -- base.txt -- then common/)
        std::vector<std::string> subs = dilc::ld::style_dirs(opt_.controls_dir, style);
        subs.push_back("common");
        for (const std::string& sub : subs)
        {
            const fs::path dir = fs::u8path(opt_.controls_dir) / sub;
            if (!fs::is_directory(dir, ec))
                continue;
            for (const auto& f : fs::directory_iterator(dir, ec))
            {
                if (f.path().extension() != ".dil")
                    continue;
                std::string name;
                bool        up = true;
                for (const char c : f.path().stem().generic_u8string())
                {
                    if (c == '_')
                    {
                        up = true;
                        continue;
                    }
                    name += up && c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
                    up = false;
                }
                if (!control_files_.count(name))
                    control_files_[name] = f.path().generic_u8string();
            }
        }
    }

    //--- symbols ---------------------------------------------------------------
    static std::string prop_detail(const PropDecl& p)
    {
        std::string s;
        if (p.persist) s += "persist ";
        if (p.readonly) s += "readonly ";
        if (p.required) s += "required ";
        s += p.is_alias ? "property alias " : "property " + type_name(p.type) + " ";
        s += p.dotted.empty() ? p.name : p.dotted;
        if (p.is_alias)
            s += ": " + p.alias_obj + "." + p.alias_prop;
        return s;
    }

    static std::string func_detail(const FuncDecl& f)
    {
        std::string s = "function " + f.name + "(";
        for (size_t i = 0; i < f.params.size(); ++i)
        {
            if (i)
                s += ", ";
            s += f.params[i].name;
            if (!f.params[i].inferred)
                s += ": " + type_name(f.params[i].type);
        }
        s += ")";
        if (f.ret_declared)
            s += " -> " + type_name(f.ret);
        return s;
    }

    static std::string signal_detail(const CallbackDecl& c)
    {
        std::string s = "signal " + c.name + "(";
        for (size_t i = 0; i < c.params.size(); ++i)
        {
            if (i)
                s += ", ";
            if (!c.params[i].name.empty())
                s += c.params[i].name + ": ";
            s += type_name(c.params[i].type);
        }
        return s + ")";
    }

    SymRef ref(const std::string& path, const Loc& l, const std::string& kind, const std::string& detail,
               const std::string& container = "")
    {
        SymRef r;
        r.path = path;
        r.line = l.line;
        r.col  = l.col;
        r.kind = kind;
        r.detail = detail;
        r.container = container;
        r.ok = true;
        return r;
    }

    // A component by name, in this file, what it imports, or the controls.
    struct CompHit
    {
        const Component*      comp = nullptr;
        std::shared_ptr<File> file;   // keeps it alive
        std::string           path;
    };

    CompHit find_component(const std::string& name, const std::string& from_path, int depth = 0)
    {
        std::set<std::string> seen;
        CompHit hit = find_component_in(name, from_path, seen);
        if (hit.comp)
            return hit;
        const std::string style = style_for(from_path);
        load_controls(style);
        const auto it = control_files_.find(name);
        if (it != control_files_.end())
        {
            const Parsed*         p  = parsed(it->second);
            const std::shared_ptr<File> f = ast_of(p);
            if (f)
                for (const Component& c : f->components)
                    if (c.name == name)
                        return { &c, f, it->second };
        }
        (void)depth;
        return {};
    }

    CompHit find_component_in(const std::string& name, const std::string& path, std::set<std::string>& seen)
    {
        const std::string key = path_key(path);
        if (!seen.insert(key).second)
            return {};
        const Parsed*               p = parsed(path);
        const std::shared_ptr<File> f = ast_of(p);
        if (!f)
            return {};
        for (const Component& c : f->components)
            if (c.name == name)
                return { &c, f, path };
        if (p)
            for (const std::string& imp : p->imports)
            {
                CompHit h = find_component_in(name, imp, seen);
                if (h.comp)
                    return h;
            }
        return {};
    }

    struct GlobalHit
    {
        const GlobalDecl* g = nullptr;
        const EnumDecl*   e = nullptr;
        const StructDecl* s = nullptr;
        const NativeTypeDecl*    nt = nullptr;
        const NativeElementDecl* ne = nullptr;
        std::shared_ptr<File> file;
        std::string           path;
    };

    GlobalHit find_global(const std::string& name, const std::string& path, std::set<std::string>& seen)
    {
        const std::string key = path_key(path);
        if (!seen.insert(key).second)
            return {};
        const Parsed*               p = parsed(path);
        const std::shared_ptr<File> f = ast_of(p);
        if (!f)
            return {};
        GlobalHit h;
        h.file = f;
        h.path = path;
        for (const GlobalDecl& g : f->globals)
            if (g.name == name) { h.g = &g; return h; }
        for (const EnumDecl& e : f->enums)
            if (e.name == name) { h.e = &e; return h; }
        for (const StructDecl& s : f->structs)
            if (s.name == name) { h.s = &s; return h; }
        for (const NativeTypeDecl& n : f->native_types)
            if (n.name == name) { h.nt = &n; return h; }
        for (const NativeElementDecl& n : f->native_elements)
            if (n.name == name) { h.ne = &n; return h; }
        if (p)
            for (const std::string& imp : p->imports)
            {
                GlobalHit r = find_global(name, imp, seen);
                if (r.g || r.e || r.s || r.nt || r.ne)
                    return r;
            }
        return {};
    }

    GlobalHit find_global(const std::string& name, const std::string& path)
    {
        std::set<std::string> seen;
        GlobalHit             h = find_global(name, path, seen);
        if (h.g || h.e || h.s || h.nt || h.ne)
            return h;
        // The Theme global lives in the style's theme.dil.
        const std::string style = style_for(path);
        std::vector<std::string> subs = dilc::ld::style_dirs(opt_.controls_dir, style);
        subs.push_back("common");
        for (const std::string& sub : subs)
        {
            const fs::path t = fs::u8path(opt_.controls_dir) / sub / "theme.dil";
            std::error_code ec;
            if (fs::exists(t, ec))
            {
                std::set<std::string> seen2;
                GlobalHit             g2 = find_global(name, t.generic_u8string(), seen2);
                if (g2.g || g2.e || g2.s)
                    return g2;
            }
        }
        return {};
    }

    // Walks the element tree of a component for `id: name`.
    static const Element* find_id(const Element& e, const std::string& id)
    {
        if (e.id == id)
            return &e;
        for (const ElementPtr& c : e.children)
            if (c)
                if (const Element* r = find_id(*c, id))
                    return r;
        return nullptr;
    }

    static void collect_ids(const Element& e, std::vector<const Element*>& out)
    {
        if (!e.id.empty())
            out.push_back(&e);
        for (const ElementPtr& c : e.children)
            if (c)
                collect_ids(*c, out);
    }

    // A property, function or signal of a component, following its base.
    SymRef find_member(const Component& c, const std::string& path, const std::string& name, int depth = 0)
    {
        for (const PropDecl& p : c.props)
            if (p.name == name || p.dotted == name)
                return ref(path, p.loc, "property", prop_detail(p), c.name);
        for (const FuncDecl& f : c.funcs)
            if (f.name == name)
                return ref(path, f.loc, "function", func_detail(f), c.name);
        for (const CallbackDecl& s : c.callbacks)
            if (s.name == name)
                return ref(path, s.loc, "signal", signal_detail(s), c.name);
        if (depth < 8 && !c.base.empty())
        {
            const CompHit h = find_component(c.base, path);
            if (h.comp && h.comp != &c)
                return find_member(*h.comp, h.path, name, depth + 1);
        }
        return SymRef();
    }

    static std::string enum_detail(const EnumDecl& e)
    {
        std::string s = "enum " + e.name + " { ";
        for (size_t i = 0; i < e.items.size(); ++i)
            s += (i ? ", " : "") + e.items[i].name;
        return s + " }";
    }

    static std::string struct_detail(const StructDecl& st)
    {
        std::string s = "struct " + st.name + " { ";
        for (size_t i = 0; i < st.fields.size(); ++i)
            s += (i ? ", " : "") + st.fields[i].name + ": " + type_name(st.fields[i].type);
        return s + " }";
    }

    // The component around a line: the last one that starts at or above it.
    const Component* component_at(const File& f, int line)
    {
        const Component* best = nullptr;
        for (const Component& c : f.components)
            if (c.loc.line <= line && (!best || c.loc.line >= best->loc.line))
                best = &c;
        return best;
    }

    SymRef resolve_global_member(const GlobalHit& h, const std::string& member)
    {
        if (h.g)
        {
            for (const PropDecl& p : h.g->props)
                if (p.name == member || p.dotted == member)
                    return ref(h.path, p.loc, "property", prop_detail(p), h.g->name);
            for (const FuncDecl& f : h.g->funcs)
                if (f.name == member)
                    return ref(h.path, f.loc, "function", func_detail(f), h.g->name);
            for (const CallbackDecl& s : h.g->signals)
                if (s.name == member)
                    return ref(h.path, s.loc, "signal", signal_detail(s), h.g->name);
        }
        if (h.e)
            for (const EnumItem& it : h.e->items)
                if (it.name == member)
                    return ref(h.path, it.loc, "enum member", h.e->name + "." + it.name, h.e->name);
        if (h.s)
            for (const FieldDecl& fd : h.s->fields)
                if (fd.name == member)
                    return ref(h.path, fd.loc, "field", fd.name + ": " + type_name(fd.type), h.s->name);
        if (h.ne)
        {
            for (const PropDecl& p : h.ne->props)
                if (p.name == member)
                    return ref(h.path, p.loc, "property", prop_detail(p), h.ne->name);
            for (const FuncDecl& f : h.ne->funcs)
                if (f.name == member)
                    return ref(h.path, f.loc, "function", func_detail(f), h.ne->name);
            for (const CallbackDecl& s : h.ne->signals)
                if (s.name == member)
                    return ref(h.path, s.loc, "signal", signal_detail(s), h.ne->name);
        }
        return SymRef();
    }

    SymRef resolve_global(const GlobalHit& h)
    {
        if (h.g)  return ref(h.path, h.g->loc, "global", "global " + h.g->name);
        if (h.e)  return ref(h.path, h.e->loc, "enum", enum_detail(*h.e));
        if (h.s)  return ref(h.path, h.s->loc, "struct", struct_detail(*h.s));
        if (h.nt) return ref(h.path, h.nt->loc, "native type", "native type " + h.nt->name + " class \"" + h.nt->cls + "\"");
        if (h.ne) return ref(h.path, h.ne->loc, "native element", std::string("native ") + (h.ne->object ? "object " : "element ") + h.ne->name);
        return SymRef();
    }

    // What the names under the cursor refer to. `chain` is the dotted path up
    // to and including the segment the cursor is on.
    SymRef resolve(const std::string& path, const Parsed& p, int line, const std::vector<std::string>& chain,
                   const std::string& enclosing_kind)
    {
        if (chain.empty())
            return SymRef();
        const std::shared_ptr<File> f = ast_of(&p);
        if (!f)
            return SymRef();
        const Component* comp = component_at(*f, line);
        const std::string& first = chain[0];

        // A property or a handler written inside an element: `text: ...`.
        if (chain.size() == 1 && !enclosing_kind.empty())
        {
            const CompHit h = find_component(enclosing_kind, path);
            if (h.comp)
            {
                SymRef r = find_member(*h.comp, h.path, first);
                if (r.ok)
                    return r;
                // onFooChanged: the property, onFoo: the signal
                if (first.size() > 2 && first.compare(0, 2, "on") == 0 && std::isupper((unsigned char)first[2]))
                {
                    std::string sig = first.substr(2);
                    sig[0] = (char)std::tolower((unsigned char)sig[0]);
                    if (sig.size() > 7 && sig.compare(sig.size() - 7, 7, "Changed") == 0)
                        sig = sig.substr(0, sig.size() - 7);
                    r = find_member(*h.comp, h.path, sig);
                    if (r.ok)
                        return r;
                }
            }
            // A built-in element's property (`color:` in a Rectangle, `width:`
            // in a component on an Item): the schema says it is one (dilc
            // review 2026-10-19).
            const std::string sk = schema_kind_of(enclosing_kind, path);
            if (!sk.empty())
            {
                std::string prop = first;
                if (prop.size() > 2 && prop.compare(0, 2, "on") == 0 && std::isupper((unsigned char)prop[2]) &&
                    prop.size() > 9 && prop.compare(prop.size() - 7, 7, "Changed") == 0)
                {
                    prop = prop.substr(2, prop.size() - 9);
                    prop[0] = (char)std::tolower((unsigned char)prop[0]);
                }
                if (schema_[sk].count(prop))
                {
                    SymRef r2;
                    r2.ok     = true;
                    r2.kind   = "property";
                    r2.detail = sk + "." + prop + "  (built-in)";
                    return r2;
                }
            }
        }

        // The component's own members.
        if (comp)
        {
            SymRef r = find_member(*comp, path, first);
            if (r.ok && chain.size() == 1)
                return r;

            // An element's id.
            if (comp->root)
                if (const Element* e = find_id(*comp->root, first))
                {
                    if (chain.size() == 1)
                        return ref(path, e->loc, "id", "id: " + first + "  (" + e->kind + ")", comp->name);
                    // The root's id names the component itself.
                    if (e == comp->root.get())
                    {
                        SymRef m = find_member(*comp, path, chain[1]);
                        if (m.ok)
                            return m;
                    }
                    const CompHit h = find_component(e->kind, path);
                    if (h.comp)
                    {
                        SymRef m = find_member(*h.comp, h.path, chain[1]);
                        if (m.ok)
                            return m;
                    }
                    // A built-in element's property: no declaration to go to.
                    load_schema();
                    const auto s = schema_.find(e->kind);
                    if (s != schema_.end() && s->second.count(chain[1]))
                    {
                        SymRef r2;
                        r2.ok     = true;
                        r2.kind   = "property";
                        r2.detail = e->kind + "." + chain[1] + "  (built-in)";
                        return r2;
                    }
                }
        }

        // A global, an enum, a struct, a native type.
        const GlobalHit g = find_global(first, path);
        if (g.g || g.e || g.s || g.nt || g.ne)
        {
            if (chain.size() >= 2)
            {
                SymRef m = resolve_global_member(g, chain[1]);
                if (m.ok)
                    return m;
            }
            return resolve_global(g);
        }

        // A component or control used as an element.
        const CompHit h = find_component(first, path);
        if (h.comp)
        {
            if (chain.size() >= 2)
            {
                SymRef m = find_member(*h.comp, h.path, chain[1]);
                if (m.ok)
                    return m;
            }
            return ref(h.path, h.comp->loc, "component", "component " + h.comp->name + " : " + h.comp->base);
        }

        // A built-in element kind.
        load_schema();
        if (schema_.count(first))
        {
            SymRef r;
            r.ok     = true;
            r.kind   = "element";
            r.detail = "element " + first + "  (built-in)";
            return r;
        }
        for (const Builtin& b : kNamespaces)
            if (first == b.name)
            {
                SymRef r;
                r.ok     = true;
                r.kind   = "namespace";
                r.detail = std::string(b.name) + "  (" + namespace_detail(b) + ")";
                return r;
            }
        return SymRef();
    }

    //--- the text around a cursor ------------------------------------------------
    // The blocks that enclose `off`, outermost first.
    std::vector<Frame> frames_at(const std::string& s, size_t off)
    {
        // A block's header is the member it belongs to, and DIL members end at
        // a newline: the header starts at the last line start at bracket depth
        // 0 (the rule statement_end() encodes) -- or, when the `{` is alone on
        // its line, at the line with code before it. Reading back to the last
        // `{ } ;` took `property int n: 0  Rectangle` for the header of the
        // Rectangle, so an element after any member line was not an Element
        // (dilc review 2026-10-19, L-4).
        std::vector<Frame> stack;
        size_t             i          = 0;
        size_t             seg_start  = 0;              // after the last ; { }
        size_t             line_start = 0;              // the current depth-0 line
        bool               line_code  = false;          // ...has code on it
        size_t             prev_line  = std::string::npos;   // the last depth-0 line with code
        int                pdepth     = 0;              // ( [ depth since seg_start
        size_t             item_start = std::string::npos;   // after a `[` or `,`: `[ State {`, `}, B {`
        const auto         reset      = [&](size_t at) {
            seg_start = line_start = at;
            line_code = false;
            prev_line = std::string::npos;
            pdepth    = 0;
            item_start = std::string::npos;
        };
        while (i < off && i < s.size())
        {
            const size_t sk = skip_literal(s, i);
            if (sk > i)
            {
                if (s[i] != '/')
                    line_code = true;   // a string is code; a comment is not
                i = sk;
                continue;
            }
            const char c = s[i];
            if (c == '{')
            {
                size_t h = line_code ? line_start : prev_line != std::string::npos ? prev_line : seg_start;
                if (h < seg_start)
                    h = seg_start;
                if (item_start != std::string::npos && item_start > h)
                    h = item_start;
                stack.push_back(classify(s, h, i, stack));
                reset(i + 1);
            }
            else if (c == ',')
                item_start = i + 1;
            else if (c == '}')
            {
                if (!stack.empty())
                    stack.pop_back();
                reset(i + 1);
            }
            else if (c == ';')
                reset(i + 1);
            else if (c == '(' || c == '[')
            {
                ++pdepth;
                line_code  = true;
                item_start = c == '[' ? i + 1 : std::string::npos;
            }
            else if (c == ')' || c == ']')
            {
                pdepth     = std::max(0, pdepth - 1);
                line_code  = true;
                item_start = std::string::npos;
            }
            else if (c == '\n')
            {
                if (pdepth == 0)
                {
                    if (line_code)
                        prev_line = line_start;
                    line_start = i + 1;
                    line_code  = false;
                }
            }
            else if (!std::isspace((unsigned char)c))
                line_code = true;
            ++i;
        }
        return stack;
    }

    static std::string trim(const std::string& s)
    {
        size_t a = 0, b = s.size();
        while (a < b && std::isspace((unsigned char)s[a])) ++a;
        while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
        return s.substr(a, b - a);
    }

    // What the `{` at `open` starts, from the header before it.
    Frame classify(const std::string& s, size_t seg_start, size_t open, const std::vector<Frame>& outer)
    {
        Frame f;
        f.open = open;
        // The header: the text since the last delimiter, less comments, one line of it.
        std::string header;
        for (size_t i = seg_start; i < open;)
        {
            const size_t sk = skip_literal(s, i);
            if (sk > i)
            {
                if (s[i] == '/')
                    header += ' ';
                else
                    header += "\"\"";
                i = sk;
                continue;
            }
            header.push_back(s[i] == '\n' || s[i] == '\r' ? ' ' : s[i]);
            ++i;
        }
        header = trim(header);

        auto word_at = [&](size_t& i) {
            const size_t b = i;
            while (i < header.size() && is_ident_char(header[i]))
                ++i;
            return header.substr(b, i - b);
        };

        // `Name`, `Name : Base`, `Name on prop`
        size_t i = 0;
        const std::string w1 = word_at(i);
        if (!outer.empty() && outer.back().kind == Frame::K::Foreign)
        {
            f.kind = Frame::K::Foreign;   // a brace inside C++ or GLSL
            return f;
        }
        if (!w1.empty())
        {
            size_t j = i;
            while (j < header.size() && header[j] == ' ') ++j;
            const bool upper = std::isupper((unsigned char)w1[0]) != 0;
            if (j == header.size() && (w1 == "native" || w1 == "fragment" || w1 == "vertex"))
            {
                f.kind = Frame::K::Foreign;
                return f;
            }
            if (j == header.size() && upper)
            {
                f.kind = Frame::K::Element;
                f.elem = w1;
                if (outer.empty())
                {
                    f.comp = w1;
                    f.elem = "Item";
                }
                return f;
            }
            if (j == header.size() && !upper && w1 != "else" && w1 != "native" && w1 != "fragment" &&
                w1 != "in" && w1 != "out")
            {
                f.kind = Frame::K::Group;
                f.elem = w1;
                return f;
            }
            if (j < header.size() && header[j] == ':' && upper && outer.empty())
            {
                size_t k = j + 1;
                while (k < header.size() && header[k] == ' ') ++k;
                const std::string base = word_at(k);
                if (!base.empty() && k == header.size())
                {
                    f.kind = Frame::K::Element;
                    f.comp = w1;
                    f.elem = base;
                    return f;
                }
            }
            if (upper && header.compare(j, 3, "on ") == 0)
            {
                f.kind = Frame::K::Element;
                f.elem = w1;
                return f;
            }
            if (w1 == "function" || (w1 == "property" && header.find("function") != std::string::npos))
            {
                f.kind = Frame::K::Function;
                return f;
            }
            if (w1 == "enum" || w1 == "struct" || w1 == "global" || w1 == "native")
            {
                f.kind = Frame::K::Decl;
                return f;
            }
            if (w1 == "if" || w1 == "for" || w1 == "while" || w1 == "else" || w1 == "switch")
            {
                // At element level `if`/`for` hold elements, in a body they hold statements.
                const bool in_body = !outer.empty() && (outer.back().kind == Frame::K::Function ||
                                                        outer.back().kind == Frame::K::Handler ||
                                                        outer.back().kind == Frame::K::Stmt);
                f.kind = in_body ? Frame::K::Stmt : Frame::K::Other;
                if (!in_body && !outer.empty())
                {
                    // An element block: what it holds belongs to the element around it.
                    f.kind = outer.back().kind;
                    f.elem = outer.back().elem;
                    f.comp = outer.back().comp;
                }
                return f;
            }
        }
        // `onClicked:`, `Component.onCompleted:`, `x:` -- a block after a colon.
        {
            const size_t colon = header.rfind(':');
            if (colon != std::string::npos && colon + 1 == header.size())
            {
                std::string name = trim(header.substr(0, colon));
                const size_t dot = name.rfind('.');
                const std::string last = dot == std::string::npos ? name : name.substr(dot + 1);
                f.kind = last.size() > 2 && last.compare(0, 2, "on") == 0 && std::isupper((unsigned char)last[2])
                             ? Frame::K::Handler
                             : Frame::K::Stmt;
                return f;
            }
        }
        // `x: Kind {` -- an element as a value.
        {
            const size_t colon = header.rfind(':');
            if (colon != std::string::npos)
            {
                size_t k = colon + 1;
                while (k < header.size() && header[k] == ' ') ++k;
                const std::string kind = [&] { size_t q = k; return word_at(q); }();
                if (!kind.empty() && std::isupper((unsigned char)kind[0]))
                {
                    f.kind = Frame::K::Element;
                    f.elem = kind;
                    return f;
                }
            }
        }
        // Inside a body, a bare block is a statement block.
        if (!outer.empty() && (outer.back().kind == Frame::K::Function || outer.back().kind == Frame::K::Handler ||
                               outer.back().kind == Frame::K::Stmt))
        {
            f.kind = Frame::K::Stmt;
            return f;
        }
        f.kind = Frame::K::Other;
        return f;
    }

    // Whether the word at `b` starts a member: only blanks before it on its
    // line, or the `{` / `;` of a one-line block.
    static bool member_start(const Text& t, int line, size_t b)
    {
        const size_t ls = t.starts[(size_t)line];
        size_t       p  = b;
        while (p > ls && (t.s[p - 1] == ' ' || t.s[p - 1] == '\t'))
            --p;
        if (p == ls)
            return true;
        // A `{` inside a string is a hole (`"hi {cou|"`), not a block.
        return (t.s[p - 1] == '{' || t.s[p - 1] == ';') && !in_string_or_comment(t.s, p - 1);
    }

    // The `let` and parameter names visible before `off` in the body whose `{`
    // is at `open`.
    static void collect_locals(const std::string& s, size_t open, size_t off, std::set<std::string>& out)
    {
        const size_t body_open = open + 1;
        // Parameters: the ( ) before the function's brace -- `f(a, b) -> int {`,
        // `(m) => {`, `)` on the line above. The scan starts AT the brace: from
        // after it, it met the brace at once and never found a parameter
        // (dilc review 2026-10-19, L-8). It stays on the header's line.
        size_t p = open;
        while (p > 0 && std::isspace((unsigned char)s[p - 1]))
            --p;
        while (p > 0 && s[p - 1] != ')' && s[p - 1] != ';' && s[p - 1] != '}' && s[p - 1] != '{' && s[p - 1] != '\n')
            --p;
        if (p > 0 && s[p - 1] == ')')
        {
            size_t q = p - 1;
            int    depth = 1;
            while (q > 0 && depth > 0)
            {
                --q;
                if (s[q] == ')') ++depth;
                if (s[q] == '(') --depth;
            }
            const std::string params = s.substr(q + 1, p - 1 - q - 1);
            std::stringstream ss(params);
            std::string       item;
            while (std::getline(ss, item, ','))
            {
                size_t a = 0;
                while (a < item.size() && std::isspace((unsigned char)item[a])) ++a;
                size_t b = a;
                while (b < item.size() && is_ident_char(item[b])) ++b;
                if (b > a)
                    out.insert(item.substr(a, b - a));
            }
        }
        // `for x in`, `let x`, `var x`, `const x`, and an arrow's parameter.
        size_t i = body_open;
        while (i < off && i < s.size())
        {
            const size_t sk = skip_literal(s, i);
            if (sk > i)
            {
                i = sk;
                continue;
            }
            if (is_ident_char(s[i]) && (i == 0 || !is_ident_char(s[i - 1])))
            {
                size_t e = i;
                while (e < s.size() && is_ident_char(s[e])) ++e;
                const std::string w = s.substr(i, e - i);
                if (w == "let" || w == "var" || w == "const" || w == "for")
                {
                    size_t a = e;
                    for (;;)
                    {
                        while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
                        size_t b = a;
                        while (b < s.size() && is_ident_char(s[b])) ++b;
                        if (b == a)
                            break;
                        out.insert(s.substr(a, b - a));
                        // let a = 1, b = 2 : more names after a comma at depth 0 of this statement
                        a = b;
                        if (w == "for")
                            break;
                        int depth = 0;
                        while (a < s.size() && s[a] != '\n' && s[a] != ';')
                        {
                            if (s[a] == '(' || s[a] == '[' || s[a] == '{') ++depth;
                            if (s[a] == ')' || s[a] == ']' || s[a] == '}') --depth;
                            if (s[a] == ',' && depth == 0)
                                break;
                            ++a;
                        }
                        if (a < s.size() && s[a] == ',')
                            ++a;
                        else
                            break;
                    }
                }
                i = e;
                continue;
            }
            ++i;
        }
    }

    //--- requests ----------------------------------------------------------------
    Json completion_item(const std::string& label, int kind, const std::string& detail = "",
                         const std::string& insert = "", bool snippet = false)
    {
        Json j = Json::Obj();
        j.set("label", Json::Str(label)).set("kind", Json::Num(kind));
        if (!detail.empty())
            j.set("detail", Json::Str(detail));
        if (!insert.empty())
        {
            j.set("insertText", Json::Str(insert));
            if (snippet)
                j.set("insertTextFormat", Json::Num(2));
        }
        return j;
    }

    // The properties an element of `kind` takes: the built-in table for a
    // built-in kind, the declarations of a component and its bases.
    void kind_members(const std::string& kind, const std::string& path, std::map<std::string, Json>& out,
                      int depth = 0)
    {
        if (depth > 8 || kind.empty())
            return;
        load_schema();
        const auto s = schema_.find(kind);
        if (s != schema_.end())
            for (const std::string& n : s->second)
                if (!out.count(n))
                    out[n] = completion_item(n, 10 /*Property*/, kind);
        const CompHit h = find_component(kind, path);
        if (h.comp)
        {
            for (const PropDecl& p : h.comp->props)
            {
                const std::string n = p.dotted.empty() ? p.name : p.dotted;
                out[n] = completion_item(n, 10, prop_detail(p));
            }
            for (const FuncDecl& f : h.comp->funcs)
                out[f.name] = completion_item(f.name, 2 /*Method*/, func_detail(f));
            for (const CallbackDecl& c : h.comp->callbacks)
            {
                std::string on = "on" + c.name;
                on[2] = (char)std::toupper((unsigned char)on[2]);
                out[on] = completion_item(on, 23 /*Event*/, signal_detail(c));
            }
            if (h.comp->base != kind)
                kind_members(h.comp->base, h.path, out, depth + 1);
        }
    }

    // The built-in kind a component (or a built-in kind) is: its base chain
    // followed to the first kind the schema knows; "" when none.
    std::string schema_kind_of(const std::string& kind, const std::string& path)
    {
        load_schema();
        std::string k = kind;
        std::string from = path;
        for (int depth = 0; depth < 8 && !k.empty(); ++depth)
        {
            if (schema_.count(k))
                return k;
            const CompHit h = find_component(k, from);
            if (!h.comp || h.comp->base == k)
                break;
            k    = h.comp->base;
            from = h.path;
        }
        return std::string();
    }

    // After `import "`: the .dil files and folders where the typed path
    // points, relative to the file (dilc review 2026-10-19). `from` is the
    // string's first character, `to` its closing quote (or the line's end).
    Json import_completion(Json& result, const Text& text, const std::string& path, size_t from, size_t off,
                           size_t to)
    {
        const std::string typed = text.s.substr(from, off - from);
        const size_t      slash = typed.find_last_of('/');
        const std::string dir   = slash == std::string::npos ? std::string() : typed.substr(0, slash + 1);
        size_t seg_from = from + (slash == std::string::npos ? 0 : slash + 1);
        size_t seg_to   = off;
        while (seg_to < to && text.s[seg_to] != '/' && text.s[seg_to] != '"')
            ++seg_to;
        std::map<std::string, Json> out;
        std::error_code ec;
        const fs::path base = fs::u8path(path).parent_path() / fs::u8path(dir);
        if (fs::is_directory(base, ec))
        {
            int n = 0;
            for (const auto& e : fs::directory_iterator(base, ec))
            {
                if (++n > 2000)
                    break;
                const std::string name = e.path().filename().generic_u8string();
                if (name.empty() || name[0] == '.')
                    continue;
                std::error_code ec2;
                if (e.is_directory(ec2))
                {
                    if (name == "build" || name == "out" || name == "node_modules")
                        continue;
                    out[name + "/"] = completion_item(name + "/", 19 /*Folder*/, "folder");
                }
                else if (ext_of(name) == ".dil" && path_key(e.path().generic_u8string()) != path_key(path))
                    out[name] = completion_item(name, 17 /*File*/, "DIL file");
            }
        }
        if (dir.empty() || dir == "./" || (dir.size() >= 3 && dir.compare(dir.size() - 3, 3, "../") == 0))
            out["../"] = completion_item("../", 19, "folder");
        return finish_completion(result, out, text, seg_from, seg_to);
    }

    // The style the editor works in: the initializationOptions override, else
    // the app's -- the check child's and completion's, one rule (L-16).
    std::string style_for(const std::string& path)
    {
        {
            std::lock_guard<std::mutex> lock(mu_);
            if (overrides_.set && !overrides_.style.empty())
                return overrides_.style;
        }
        return config_for(path).style;
    }

    void all_element_kinds(const std::string& path, std::map<std::string, Json>& out)
    {
        load_schema();
        for (const auto& kv : schema_)
            out[kv.first] = completion_item(kv.first, 7 /*Class*/, "element");
        const std::string style = style_for(path);
        load_controls(style);
        for (const auto& kv : control_files_)
            if (kv.first != "Theme")
                out[kv.first] = completion_item(kv.first, 7, "control");
        // This file's components and everything it imports.
        std::set<std::string> seen;
        std::function<void(const std::string&)> walk = [&](const std::string& fpath) {
            if (!seen.insert(path_key(fpath)).second)
                return;
            const Parsed*               p = parsed(fpath);
            const std::shared_ptr<File> f = ast_of(p);
            if (!f)
                return;
            for (const Component& c : f->components)
                out[c.name] = completion_item(c.name, 7, "component in " + fs::u8path(fpath).filename().generic_u8string());
            for (const NativeElementDecl& n : f->native_elements)
                out[n.name] = completion_item(n.name, 7, "native element");
            if (p)
                for (const std::string& imp : p->imports)
                    walk(imp);
        };
        walk(path);
    }

    void global_names(const std::string& path, std::map<std::string, Json>& out)
    {
        std::set<std::string> seen;
        std::function<void(const std::string&)> walk = [&](const std::string& fpath) {
            if (!seen.insert(path_key(fpath)).second)
                return;
            const Parsed*               p = parsed(fpath);
            const std::shared_ptr<File> f = ast_of(p);
            if (!f)
                return;
            for (const GlobalDecl& g : f->globals)
                out[g.name] = completion_item(g.name, 9 /*Module*/, "global");
            for (const EnumDecl& e : f->enums)
                out[e.name] = completion_item(e.name, 13 /*Enum*/, "enum");
            for (const StructDecl& s : f->structs)
                out[s.name] = completion_item(s.name, 22 /*Struct*/, "struct");
            for (const NativeTypeDecl& n : f->native_types)
                out[n.name] = completion_item(n.name, 7, "native type");
            for (const NativeElementDecl& n : f->native_elements)
                out[n.name] = completion_item(n.name, 7, n.object ? "native object" : "native element");
            if (p)
                for (const std::string& imp : p->imports)
                    walk(imp);
        };
        walk(path);
        const std::string style = style_for(path);
        const fs::path  theme = fs::u8path(opt_.controls_dir) / style / "theme.dil";
        std::error_code ec;
        if (fs::exists(theme, ec))
            walk(theme.generic_u8string());
        else
            walk((fs::u8path(opt_.controls_dir) / "common" / "theme.dil").generic_u8string());
    }

    Json on_completion(const Json& params)
    {
        Json result = Json::Obj();
        result.set("isIncomplete", Json::Bool(false));
        Json items = Json::Arr();

        const std::string uri = params.find("textDocument") ? params.find("textDocument")->str("uri") : "";
        const Json*       pos = params.find("position");
        if (!pos)
            return result.set("items", items);

        std::string path;
        Text        text;
        {
            std::lock_guard<std::mutex> lock(mu_);
            Doc* d = doc_for_uri(uri);
            if (!d)
                return result.set("items", items);
            path = d->path;
            text = d->text;
        }
        const int    line = text.clamp_line(pos->integer("line"));
        const int    ch   = std::max(0, pos->integer("character"));
        const size_t off  = text.offset(line, ch);
        const std::string& s = text.s;

        const std::string ext = ext_of(path);
        std::map<std::string, Json> out;

        // `import "../li|`: the .dil files and folders where the typed path points
        // (a .nav imports the .dil that declares its parameters' types).
        if (ext == ".dil" || ext == ".nav")
        {
            const size_t ls  = text.starts[(size_t)line];
            const size_t le  = text.line_end((size_t)line);
            const std::string ln = s.substr(ls, le - ls);
            const size_t imp = ln.find("import");
            const size_t q1  = imp == std::string::npos ? imp : ln.find('"', imp);
            if (imp != std::string::npos && trim(ln.substr(0, imp)).empty() && q1 != std::string::npos &&
                trim(ln.substr(imp + 6, q1 - imp - 6)).empty() && off > ls + q1)
            {
                const size_t q2 = ln.find('"', q1 + 1);
                if (q2 == std::string::npos || off <= ls + q2)
                    return import_completion(result, text, path, ls + q1 + 1, off,
                                             q2 == std::string::npos ? le : ls + q2);
            }
        }

        bool in_comment = false;
        if (in_string_or_comment(s, off, &in_comment))
        {
            // Inside a string only a `{hole}` completes, and this server does not know one
            // from a word in a sentence.
            bool hole = false;
            {
                size_t b = off;
                while (b > text.starts[(size_t)line] && s[b - 1] != '{' && s[b - 1] != '}' && s[b - 1] != '"')
                    --b;
                hole = b > text.starts[(size_t)line] && s[b - 1] == '{';
            }
            if (in_comment || !hole || ext != ".dil")
                return result.set("items", items);
        }

        // The word being typed, with its dots: `card.wid`, `anchors.fi`, `Lay`.
        size_t wb = off;
        while (wb > text.starts[(size_t)line] && (is_ident_char(s[wb - 1]) || s[wb - 1] == '.'))
            --wb;
        const std::string word = s.substr(wb, off - wb);
        const size_t      dot  = word.rfind('.');
        const size_t      seg_start = dot == std::string::npos ? wb : wb + dot + 1;   // replaced range for a member
        // ...to the end of the word the cursor is in: accepting `root` over
        // `ro|ot` must not leave `rootot` (dilc review 2026-10-19, L-14).
        size_t seg_end = off;
        while (seg_end < s.size() && is_ident_char(s[seg_end]))
            ++seg_end;

        if (ext == ".nav")
        {
            nav_completion(text, path, word, dot, wb, out);
            return finish_completion(result, out, text, seg_start, seg_end);
        }

        if (ext == ".req" || ext == ".qry")
        {
            static const char* const kReq[] = { "id", "use request", "base", "url", "verb", "header", "param",
                                                "timeout", "retry", "redirects", "cookies", "proxy", "agent",
                                                "tls", "auth", "result", "discard", "body", "Service" };
            static const char* const kQry[] = { "Database", "Migration", "id", "table", "query", "returns",
                                                "unchecked", "use", "property", "require", "source",
                                                "connection", "versions", "version", "sql", "entity", "map",
                                                "kind", "where", "set", "order", "limit", "offset", "instance",
                                                "instances", "conflict", "into", "native", "Baseline",
                                                "ensure column", "allow extra" };
            if (ext == ".req")
                for (const char* k : kReq) out[k] = completion_item(k, 14);
            else
                for (const char* k : kQry) out[k] = completion_item(k, 14);
            // Names the file declares: `use request Service` and `use X` want its block names.
            for (size_t i = 0; i + 1 < s.size();)
            {
                const size_t sk = skip_literal(s, i);
                if (sk > i) { i = sk; continue; }
                if (std::isupper((unsigned char)s[i]) && (i == 0 || !is_ident_char(s[i - 1])))
                {
                    size_t e = i;
                    while (e < s.size() && is_ident_char(s[e])) ++e;
                    size_t j = e;
                    while (j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
                    if (j < s.size() && s[j] == '{')
                        out[s.substr(i, e - i)] = completion_item(s.substr(i, e - i), 7, "block");
                    i = e;
                    continue;
                }
                ++i;
            }
            return finish_completion(result, out, text, seg_start, seg_end);
        }

        const std::vector<Frame> frames = frames_at(s, off);
        const Frame*             top    = frames.empty() ? nullptr : &frames.back();

        // What precedes the word on its line decides what kind of place this is.
        // A closed block comment ahead of the word is not code: `/*x*/ Re` is
        // still a member place (dilc review pass 2, 2026-10-18).
        std::string before = s.substr(text.starts[(size_t)line], wb - text.starts[(size_t)line]);
        for (size_t b = 0; b + 1 < before.size();)
        {
            if (before[b] == '/' && before[b + 1] == '*')
            {
                const size_t ce = before.find("*/", b + 2);
                if (ce == std::string::npos)
                    break;
                before.replace(b, ce + 2 - b, std::string(ce + 2 - b, ' '));
                b = ce + 2;
            }
            else
                ++b;
        }
        std::string btrim = trim(before);
        // After the `{` or `;` of a one-line block, a member starts as at a line's start.
        if (!btrim.empty() && member_start(text, line, wb))
            btrim.clear();

        // Inside `native { }` or a shader's `fragment { }`: C++ or GLSL, not DIL
        // (dilc review 2026-10-19, L-13).
        for (const Frame& fr : frames)
            if (fr.kind == Frame::K::Foreign)
                return result.set("items", items);

        const Parsed*               parsed_doc = parsed(path);
        const std::shared_ptr<File> f          = ast_of(parsed_doc);
        const Component*            comp       = f ? component_at(*f, line + 1) : nullptr;
        // An id: in this parse, or in the last one without an error -- the
        // half-typed `x: btn.` itself may have cost the block its ids.
        const std::shared_ptr<File> fclean = clean_ast_of(parsed_doc);
        // ...or, failing both, in the text: the element whose block holds `id: name`.
        const auto find_elem_id = [&](const std::string& name) -> std::string {
            if (comp && comp->root)
                if (const Element* e = find_id(*comp->root, name))
                    return e->kind;
            if (fclean && fclean != f)
                if (const Component* cc = component_at(*fclean, line + 1))
                    if (cc->root)
                        if (const Element* e = find_id(*cc->root, name))
                            return e->kind;
            if (name.empty() || !is_ident_char(name[0]))
                return std::string();
            for (size_t at = s.find(name); at != std::string::npos; at = s.find(name, at + 1))
            {
                if ((at > 0 && is_ident_char(s[at - 1])) ||
                    (at + name.size() < s.size() && is_ident_char(s[at + name.size()])))
                    continue;
                size_t q = at;
                while (q > 0 && (s[q - 1] == ' ' || s[q - 1] == '\t'))
                    --q;
                if (q == 0 || s[q - 1] != ':')
                    continue;
                --q;
                while (q > 0 && (s[q - 1] == ' ' || s[q - 1] == '\t'))
                    --q;
                if (q < 2 || s.compare(q - 2, 2, "id") != 0 || (q > 2 && is_ident_char(s[q - 3])))
                    continue;
                if (in_string_or_comment(s, at))
                    continue;
                const std::vector<Frame> fr = frames_at(s, at);
                if (!fr.empty() && fr.back().kind == Frame::K::Element)
                    return fr.back().comp.empty() ? fr.back().elem : fr.back().comp;
            }
            return std::string();
        };

        // After a dot: the members of what is on its left.
        if (dot != std::string::npos)
        {
            const std::string left = word.substr(0, dot);
            const size_t      d2   = left.find('.');
            const std::string head = d2 == std::string::npos ? left : left.substr(0, d2);
            if (left.find('.') == std::string::npos)
            {
                bool handled = false;
                // The root element's id names the component itself: its own
                // properties first (dilc review 2026-10-19, L-15), as hover does.
                if (comp && comp->root && comp->root->id == head)
                {
                    kind_members(comp->name, path, out);
                    handled = true;
                }
                if (!handled)
                {
                    const std::string k = find_elem_id(head);
                    if (!k.empty())
                    {
                        kind_members(k, path, out);
                        handled = true;
                    }
                }
                // `parent.`: the element that holds the one around the cursor.
                if (!handled && head == "parent")
                {
                    size_t ke = frames.size();
                    while (ke > 0 && frames[ke - 1].kind != Frame::K::Element)
                        --ke;
                    size_t kp = ke > 0 ? ke - 1 : 0;
                    while (kp > 0 && frames[kp - 1].kind != Frame::K::Element)
                        --kp;
                    if (ke > 0 && kp > 0)
                    {
                        const Frame& pf = frames[kp - 1];
                        kind_members(pf.elem, path, out);
                        if (!pf.comp.empty() && pf.comp != pf.elem)
                            kind_members(pf.comp, path, out);
                    }
                    else
                        kind_members("Item", path, out);   // the root's holder: some Item
                    handled = true;
                }
                if (!handled)
                {
                    const GlobalHit g = find_global(head, path);
                    if (g.g)
                    {
                        for (const PropDecl& p : g.g->props) out[p.name] = completion_item(p.name, 10, prop_detail(p));
                        for (const FuncDecl& fn : g.g->funcs) out[fn.name] = completion_item(fn.name, 2, func_detail(fn));
                        for (const CallbackDecl& c : g.g->signals) out[c.name] = completion_item(c.name, 23, signal_detail(c));
                        handled = true;
                    }
                    else if (g.e)
                    {
                        for (const EnumItem& it : g.e->items) out[it.name] = completion_item(it.name, 20, g.e->name);
                        handled = true;
                    }
                    else if (g.s)
                    {
                        for (const FieldDecl& fd : g.s->fields) out[fd.name] = completion_item(fd.name, 5, type_name(fd.type));
                        handled = true;
                    }
                    else if (g.ne)
                    {
                        for (const PropDecl& p : g.ne->props) out[p.name] = completion_item(p.name, 10, prop_detail(p));
                        for (const FuncDecl& fn : g.ne->funcs) out[fn.name] = completion_item(fn.name, 2, func_detail(fn));
                        for (const EnumItem& it : g.ne->consts) out[it.name] = completion_item(it.name, 20, g.ne->name);
                        handled = true;
                    }
                }
                if (!handled)
                {
                    const Builtin* nsb = nullptr;
                    for (const Builtin& b : kNamespaces)
                        if (head == b.name && b.members && *b.members)
                            nsb = &b;
                    if (nsb)
                    {
                        std::stringstream ms(nsb->members);
                        std::string       m;
                        while (ms >> m)
                            out[m] = completion_item(m, 2, head);
                    }
                    else
                    {
                        // An attached type: what the schema knows under `Layout.`, `anchors.`, ...
                        load_schema();
                        std::string prefix = head + ".";
                        for (const auto& kv : schema_)
                            for (const std::string& n : kv.second)
                                if (n.compare(0, prefix.size(), prefix) == 0)
                                {
                                    const std::string rest = n.substr(prefix.size());
                                    if (rest.find('.') == std::string::npos)
                                        out[rest] = completion_item(rest, 10, head);
                                }
                    }
                }
            }
            else
            {
                // `a.b.c`: the group's own members. `box.border.` is the
                // group `border.` of what `box` is (dilc review 2026-10-19);
                // otherwise `anchors.x.` and the like, over every kind.
                load_schema();
                std::string kind;
                if (comp && comp->root && comp->root->id == head)
                    kind = schema_kind_of(comp->name, path);
                else
                {
                    const std::string k = find_elem_id(head);
                    if (!k.empty())
                        kind = schema_kind_of(k, path);
                }
                const std::string rest   = kind.empty() ? left : left.substr(d2 + 1);
                const std::string prefix = rest + ".";
                auto add = [&](const std::set<std::string>& names) {
                    for (const std::string& n : names)
                        if (n.compare(0, prefix.size(), prefix) == 0)
                        {
                            std::string next = n.substr(prefix.size());
                            const size_t nd  = next.find('.');
                            if (nd != std::string::npos)
                                next.erase(nd);
                            out[next] = completion_item(next, 10, left);
                        }
                };
                const auto sk = kind.empty() ? schema_.end() : schema_.find(kind);
                if (sk != schema_.end())
                    add(sk->second);
                else
                    for (const auto& kv : schema_)
                        add(kv.second);
            }
            return finish_completion(result, out, text, seg_start, seg_end);
        }

        // Member position: the start of a line in an element (or group).
        const bool member_place = top && (top->kind == Frame::K::Element || top->kind == Frame::K::Group) &&
                                  btrim.empty();
        if (member_place)
        {
            if (top->kind == Frame::K::Element)
            {
                kind_members(top->elem, path, out);
                if (!top->comp.empty() && top->comp != top->elem)
                    kind_members(top->comp, path, out);
                for (const char* k : kMemberKeywords)
                    out[k] = completion_item(k, 14 /*Keyword*/);
                for (const char* h : kCommonHandlers)
                    if (!out.count(h))
                        out[h] = completion_item(h, 23, "handler");
                all_element_kinds(path, out);
                // `Behavior on`, and the transition animations.
                // A snippet only for a client that said it takes them.
                out["Behavior on"] = snippets_
                                         ? completion_item("Behavior on", 14, "", "Behavior on ${1:x} {\n\t$0\n}", true)
                                         : completion_item("Behavior on", 14, "", "Behavior on ");
            }
            else
            {
                // A group block: `border { color: ... }` -- the group's own names.
                load_schema();
                const std::string prefix = top->elem + ".";
                for (const auto& kv : schema_)
                    for (const std::string& n : kv.second)
                        if (n.compare(0, prefix.size(), prefix) == 0)
                            out[n.substr(prefix.size())] = completion_item(n.substr(prefix.size()), 10, top->elem);
            }
            return finish_completion(result, out, text, seg_start, seg_end);
        }

        // File level.
        if (!top)
        {
            for (const char* k : kTopKeywords)
                out[k] = completion_item(k, 14);
            all_element_kinds(path, out);
            return finish_completion(result, out, text, seg_start, seg_end);
        }

        // After `property ` a type; after `: ` or in a body an expression.
        {
            const std::string bt = btrim;
            if (bt == "property" || bt == "readonly property" || bt == "required property" || bt == "persist property" ||
                bt == "default property" || bt.find("property list<") != std::string::npos ||
                (bt.size() >= 2 && bt.compare(bt.size() - 2, 2, "->") == 0) || bt.compare(0, 2, "->") == 0)
            {
                for (const char* k : kTypeNames)
                    out[k] = completion_item(k, 25 /*TypeParameter*/);
                global_names(path, out);
                return finish_completion(result, out, text, seg_start, seg_end);
            }
        }

        // An expression: a binding's value or a statement.
        for (const char* k : kStatementKeywords)
            out[k] = completion_item(k, 14);
        for (const Builtin& b : kNamespaces)
            out[b.name] = completion_item(b.name, 9, namespace_detail(b));
        global_names(path, out);
        if (comp)
        {
            kind_members(comp->name, path, out);
            if (comp->root)
            {
                std::vector<const Element*> ids;
                collect_ids(*comp->root, ids);
                for (const Element* e : ids)
                    out[e->id] = completion_item(e->id, 6 /*Variable*/, e->kind);
            }
            for (const EnumItem& it : comp->consts)
                out[it.name] = completion_item(it.name, 20, comp->name);
            out["parent"] = completion_item("parent", 6);
        }
        // Locals of the body around the cursor.
        for (size_t k = frames.size(); k-- > 0;)
            if (frames[k].kind == Frame::K::Function || frames[k].kind == Frame::K::Handler)
            {
                std::set<std::string> locals;
                collect_locals(s, frames[k].open, off, locals);
                for (const std::string& n : locals)
                    out[n] = completion_item(n, 6, "local");
                break;
            }
        return finish_completion(result, out, text, seg_start, seg_end);
    }

    Json finish_completion(Json& result, std::map<std::string, Json>& out, const Text& text, size_t from, size_t to)
    {
        Json items = Json::Arr();
        for (auto& kv : out)
        {
            Json it = kv.second;
            // Replace the segment being typed, so `anchors.fi` becomes `anchors.fill`.
            Json edit = Json::Obj();
            edit.set("range", make_range(text, from, to));
            const Json* ins = it.find("insertText");
            edit.set("newText", Json::Str(ins ? ins->s : kv.first));
            it.set("textEdit", edit);
            it.set("filterText", Json::Str(kv.first));
            items.push(it);
        }
        result.set("items", items);
        return result;
    }

    // The dotted name under the cursor and the segment it is on.
    static bool name_at(const std::string& s, size_t off, std::vector<std::string>& chain, size_t& from, size_t& to)
    {
        size_t b = off, e = off;
        while (b > 0 && (is_ident_char(s[b - 1])))
            --b;
        while (e < s.size() && is_ident_char(s[e]))
            ++e;
        if (b == e)
            return false;
        from = b;
        to   = e;
        // Segments to the left, joined by dots.
        std::vector<std::string> left;
        size_t                   p = b;
        while (p > 1 && s[p - 1] == '.')
        {
            size_t q = p - 1;
            size_t r = q;
            while (r > 0 && is_ident_char(s[r - 1]))
                --r;
            if (r == q)
                break;
            left.push_back(s.substr(r, q - r));
            p = r;
        }
        std::reverse(left.begin(), left.end());
        chain = left;
        chain.push_back(s.substr(b, e - b));
        return true;
    }

    Json location_json(const SymRef& r)
    {
        std::string text;
        Text        t;
        const auto  k = path_key(r.path);
        {
            std::lock_guard<std::mutex> lock(mu_);
            const auto it = docs_.find(k);
            if (it != docs_.end())
                t = it->second.text;
        }
        if (t.s.empty())
        {
            read_text(fs::u8path(r.path), text);
            t.set(text);
        }
        const size_t from = t.offset_of(Loc{ r.line, r.col });
        Json         loc  = Json::Obj();
        loc.set("uri", Json::Str(path_to_uri(fs::absolute(fs::u8path(r.path)).generic_u8string())))
            .set("range", make_range(t, from, token_end(t.s, from)));
        return loc;
    }

    struct Cursor
    {
        std::string path;
        Text        text;
        size_t      off = 0;
        int         line = 0;
        bool        ok = false;
    };

    Cursor cursor_of(const Json& params)
    {
        Cursor c;
        const Json* td  = params.find("textDocument");
        const Json* pos = params.find("position");
        if (!td || !pos)
            return c;
        std::lock_guard<std::mutex> lock(mu_);
        Doc* d = doc_for_uri(td->str("uri"));
        if (!d)
            return c;
        c.path = d->path;
        c.text = d->text;
        c.line = c.text.clamp_line(pos->integer("line"));
        c.off  = c.text.offset(c.line, std::max(0, pos->integer("character")));
        c.ok   = true;
        return c;
    }

    // The import string the cursor is in, as a path.
    bool import_target(const Cursor& c, std::string& target)
    {
        const size_t ls = c.text.starts[(size_t)c.line];
        const size_t le = c.text.line_end((size_t)c.line);
        const std::string line = c.text.s.substr(ls, le - ls);
        const size_t      imp  = line.find("import");
        if (imp == std::string::npos || trim(line.substr(0, imp)) != "")
            return false;
        const size_t q1 = line.find('"', imp);
        const size_t q2 = q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
        if (q2 == std::string::npos)
            return false;
        target = (fs::u8path(c.path).parent_path() / fs::u8path(line.substr(q1 + 1, q2 - q1 - 1))).lexically_normal().generic_u8string();
        return true;
    }

    Json on_definition(const Json& params)
    {
        const Cursor c = cursor_of(params);
        if (!c.ok)
            return Json::Null();
        std::string imp;
        if (import_target(c, imp))
        {
            std::error_code ec;
            if (fs::exists(fs::u8path(imp), ec))
            {
                SymRef r;
                r.path = imp;
                r.line = 1;
                r.col  = 1;
                r.ok   = true;
                return location_json(r);
            }
        }
        std::vector<std::string> chain;
        size_t                   b, e;
        if (!name_at(c.text.s, c.off, chain, b, e))
            return Json::Null();
        const SymRef r = resolve_at(c, chain);
        if (!r.ok || r.path.empty())
            return Json::Null();
        return location_json(r);
    }

    SymRef resolve_at(const Cursor& c, const std::vector<std::string>& chain)
    {
        const Parsed* p = parsed(c.path);
        if (!p)
            return SymRef();
        const std::vector<Frame> frames = frames_at(c.text.s, c.off);
        for (const Frame& fr : frames)
            if (fr.kind == Frame::K::Foreign)
                return SymRef();   // C++ or GLSL: its names are not DIL's
        std::string              enclosing;
        if (!frames.empty() && frames.back().kind == Frame::K::Element)
        {
            // A name at the start of a member inside an element is one of its
            // properties: at the start of a line, or after the `{` / `;` of
            // a one-line block (`Card { id: card; onTapped: ...`).
            size_t b = c.off;
            while (b > c.text.starts[(size_t)c.line] && is_ident_char(c.text.s[b - 1]))
                --b;
            if (chain.size() == 1 && member_start(c.text, c.line, b))
                enclosing = frames.back().elem;
        }
        return resolve(c.path, *p, c.line + 1, chain, enclosing);
    }

    Json on_hover(const Json& params)
    {
        const Cursor c = cursor_of(params);
        if (!c.ok)
            return Json::Null();
        std::vector<std::string> chain;
        size_t                   b, e;
        if (!name_at(c.text.s, c.off, chain, b, e))
            return Json::Null();
        const SymRef r = resolve_at(c, chain);
        if (!r.ok)
            return Json::Null();
        std::string md = "```dil\n" + r.detail + "\n```";
        if (!r.container.empty())
            md += "\n" + r.kind + " of `" + r.container + "`";
        else if (!r.kind.empty())
            md += "\n" + r.kind;
        Json contents = Json::Obj();
        contents.set("kind", Json::Str("markdown")).set("value", Json::Str(md));
        Json h = Json::Obj();
        h.set("contents", contents).set("range", make_range(c.text, b, e));
        return h;
    }

    //--- symbols -----------------------------------------------------------------
    Json symbol(const Text& t, const std::string& name, const std::string& detail, int kind, const Loc& at,
                size_t range_end, bool block)
    {
        const size_t start = t.offset_of(at);
        size_t       end   = range_end;
        if (end == std::string::npos || end < start)
            end = block ? match_brace(t.s, start) : statement_end(t.s, start);
        if (end == std::string::npos || end < start)
            end = statement_end(t.s, start);
        Json j = Json::Obj();
        j.set("name", Json::Str(name.empty() ? "?" : name));
        if (!detail.empty())
            j.set("detail", Json::Str(detail));
        j.set("kind", Json::Num(kind));
        j.set("range", make_range(t, start, end));
        // The name itself: the first word of the declaration that is the name.
        size_t ns = t.s.find(name, start);
        if (ns == std::string::npos || ns > end)
            ns = start;
        j.set("selectionRange", make_range(t, ns, std::min(end, ns + name.size())));
        return j;
    }

    void element_symbols(const Text& t, const Element& e, Json& children, int depth)
    {
        if (depth > 12)
            return;
        if (!e.id.empty())
            children.push(symbol(t, e.id, e.kind, 13 /*Variable*/, e.loc, std::string::npos, true));
        for (const ElementPtr& c : e.children)
            if (c)
                element_symbols(t, *c, children, depth + 1);
    }

    Json document_symbols(const std::string& path)
    {
        Json          out = Json::Arr();
        const Parsed* p   = parsed(path);
        const std::shared_ptr<File> f = ast_of(p);
        if (!p || !f)
            return out;
        const Text& t = p->text;

        for (const EnumDecl& e : f->enums)
        {
            if (e.imported)
                continue;
            Json s = symbol(t, e.name, "", 10, e.loc, std::string::npos, true);
            Json ch = Json::Arr();
            for (const EnumItem& it : e.items)
                ch.push(symbol(t, it.name, "", 22, it.loc, std::string::npos, false));
            s.set("children", ch);
            out.push(s);
        }
        for (const StructDecl& st : f->structs)
        {
            if (st.imported || st.builtin)
                continue;
            Json s = symbol(t, st.name, "", 23, st.loc, std::string::npos, true);
            Json ch = Json::Arr();
            for (const FieldDecl& fd : st.fields)
                ch.push(symbol(t, fd.name, type_name(fd.type), 8, fd.loc, std::string::npos, false));
            s.set("children", ch);
            out.push(s);
        }
        for (const GlobalDecl& g : f->globals)
        {
            if (g.imported)
                continue;
            Json s = symbol(t, g.name, "global", 3, g.loc, std::string::npos, true);
            Json ch = Json::Arr();
            for (const PropDecl& pr : g.props)
                ch.push(symbol(t, pr.dotted.empty() ? pr.name : pr.dotted, type_name(pr.type), 7, pr.loc, std::string::npos, false));
            for (const FuncDecl& fn : g.funcs)
                ch.push(symbol(t, fn.name, func_detail(fn), 6, fn.loc, std::string::npos, true));
            for (const CallbackDecl& c : g.signals)
                ch.push(symbol(t, c.name, signal_detail(c), 24, c.loc, std::string::npos, false));
            s.set("children", ch);
            out.push(s);
        }
        for (const NativeTypeDecl& n : f->native_types)
            if (!n.imported)
                out.push(symbol(t, n.name, "native type", 5, n.loc, std::string::npos, false));
        for (const NativeElementDecl& n : f->native_elements)
        {
            if (n.imported)
                continue;
            Json s = symbol(t, n.name, n.object ? "native object" : "native element", 5, n.loc, std::string::npos, true);
            Json ch = Json::Arr();
            for (const PropDecl& pr : n.props)
                ch.push(symbol(t, pr.name, type_name(pr.type), 7, pr.loc, std::string::npos, false));
            for (const FuncDecl& fn : n.funcs)
                ch.push(symbol(t, fn.name, func_detail(fn), 6, fn.loc, std::string::npos, false));
            for (const CallbackDecl& c : n.signals)
                ch.push(symbol(t, c.name, signal_detail(c), 24, c.loc, std::string::npos, false));
            s.set("children", ch);
            out.push(s);
        }
        for (const Component& c : f->components)
        {
            if (c.imported)
                continue;
            Json s = symbol(t, c.name, ": " + c.base, 5, c.loc, std::string::npos, true);
            Json ch = Json::Arr();
            for (const PropDecl& pr : c.props)
                ch.push(symbol(t, pr.dotted.empty() ? pr.name : pr.dotted, pr.is_alias ? "alias" : type_name(pr.type), 7,
                               pr.loc, std::string::npos, false));
            for (const FuncDecl& fn : c.funcs)
                ch.push(symbol(t, fn.name, func_detail(fn), 6, fn.loc, std::string::npos, true));
            for (const CallbackDecl& cb : c.callbacks)
                ch.push(symbol(t, cb.name, signal_detail(cb), 24, cb.loc, std::string::npos, false));
            if (c.root)
                for (const ElementPtr& e : c.root->children)
                    if (e)
                        element_symbols(t, *e, ch, 0);
            // The root's id spans the component's block, as the component does:
            // statement_end() ran to the \n after `}`, one byte past the \r of
            // a CRLF file -- a child outside its parent (dilc review 2026-10-19, L-18).
            if (c.root && !c.root->id.empty())
                ch.push(symbol(t, c.root->id, c.base, 13, c.loc, std::string::npos, true));
            s.set("children", ch);
            out.push(s);
        }
        return out;
    }

    // Blocks of a .req or .qry: `Name {` at any depth.
    Json block_symbols(const std::string& path)
    {
        Json        out = Json::Arr();
        Text        t;
        {
            std::lock_guard<std::mutex> lock(mu_);
            const auto it = docs_.find(path_key(path));
            if (it != docs_.end())
                t = it->second.text;
        }
        if (t.s.empty())
        {
            std::string disk;
            read_text(fs::u8path(path), disk);
            t.set(disk);
        }
        const std::string& s = t.s;
        std::vector<Json*> stack;   // open containers' children arrays (top-level: out)
        struct Open { size_t end; Json sym; };
        // A flat pass: every `Name {` is a symbol nested by its position.
        std::vector<std::pair<size_t, size_t>> ranges;   // begin, end
        std::vector<std::string>               names;
        for (size_t i = 0; i < s.size();)
        {
            const size_t sk = skip_literal(s, i);
            if (sk > i) { i = sk; continue; }
            if (std::isalpha((unsigned char)s[i]) && (i == 0 || !is_ident_char(s[i - 1])))
            {
                size_t e = i;
                while (e < s.size() && is_ident_char(s[e])) ++e;
                // The header: words and strings up to a brace on the same line.
                size_t j = e;
                while (j < s.size() && s[j] != '\n')
                {
                    if (s[j] == ' ' || s[j] == '\t' || is_ident_char(s[j]))
                        ++j;
                    else if (s[j] == '"')
                        j = std::max(j + 1, skip_literal(s, j));
                    else
                        break;
                }
                if (j < s.size() && s[j] == '{' && s.compare(i, e - i, "native") != 0)
                {
                    const size_t end = match_brace(s, j);
                    if (end != std::string::npos)
                    {
                        ranges.emplace_back(i, end);
                        names.push_back(s.substr(i, e - i));
                        // Resume inside the block, past the rest of the header:
                        // `Database Main {` is one symbol, not `Main` nested
                        // under it (dilc review pass 2, 2026-10-18).
                        i = j + 1;
                        continue;
                    }
                }
                i = e;
                continue;
            }
            ++i;
        }
        // Nest by containment.
        std::function<Json(size_t&, size_t)> build = [&](size_t& k, size_t limit) {
            Json arr = Json::Arr();
            while (k < ranges.size() && ranges[k].first < limit)
            {
                const size_t idx = k++;
                Json         sym = Json::Obj();
                sym.set("name", Json::Str(names[idx])).set("kind", Json::Num(5))
                    .set("range", make_range(t, ranges[idx].first, ranges[idx].second))
                    .set("selectionRange", make_range(t, ranges[idx].first, ranges[idx].first + names[idx].size()));
                Json kids = build(k, ranges[idx].second);
                if (!kids.a.empty())
                    sym.set("children", kids);
                arr.push(sym);
            }
            return arr;
        };
        size_t k = 0;
        return build(k, s.size() + 1);
    }

    Json on_document_symbol(const Json& params)
    {
        const Json* td = params.find("textDocument");
        if (!td)
            return Json::Arr();
        const std::string path = uri_to_path(td->str("uri"));
        const std::string ext  = ext_of(path);
        if (ext == ".dil")
            return document_symbols(path);
        if (ext == ".req" || ext == ".qry")
            return block_symbols(path);
        if (ext == ".nav")
            return nav_symbols(path);
        return Json::Arr();
    }

    //--- .nav ----------------------------------------------------
    // A .nav is a list of lines, read here as tokens: `routes Nav`, `import "x"`,
    // `route name(params) -> Page [path "..."] [popup [over r]] [reload|keep]`.
    struct NavTok
    {
        size_t      at = 0, end = 0;
        std::string text;   // a name, a punctuation mark, or a whole string with its quotes
        bool        name = false;
    };

    static std::vector<NavTok> nav_tokens(const std::string& s)
    {
        std::vector<NavTok> out;
        for (size_t i = 0; i < s.size();)
        {
            const size_t sk = skip_literal(s, i);
            if (sk > i)
            {
                if (s[i] != '/')
                    out.push_back(NavTok{ i, sk, s.substr(i, sk - i), false });
                i = sk;
                continue;
            }
            if (std::isspace((unsigned char)s[i]))
            {
                ++i;
                continue;
            }
            if (is_ident_char(s[i]))
            {
                size_t e = i;
                while (e < s.size() && is_ident_char(s[e]))
                    ++e;
                out.push_back(NavTok{ i, e, s.substr(i, e - i), true });
                i = e;
                continue;
            }
            const size_t n = s.compare(i, 2, "->") == 0 ? 2 : 1;
            out.push_back(NavTok{ i, i + n, s.substr(i, n), false });
            i += n;
        }
        return out;
    }

    Text nav_text(const std::string& path)
    {
        {
            std::lock_guard<std::mutex> lock(mu_);
            const auto it = docs_.find(path_key(path));
            if (it != docs_.end())
                return it->second.text;
        }
        std::string disk;
        read_text(fs::u8path(path), disk);
        Text t;
        t.set(disk);
        return t;
    }

    // The outline: the `routes` table, and under it each route with its
    // parameters and page as the detail (`(id: int) -> BookPage`).
    Json nav_symbols(const std::string& path)
    {
        const Text                t    = nav_text(path);
        const std::vector<NavTok> toks = nav_tokens(t.s);
        Json                      top  = Json::Arr();
        Json                      routes = Json::Arr();
        size_t                    table_at = std::string::npos, table_end = 0;
        std::string               table_name;
        const auto starts_item = [&](size_t k) {
            return toks[k].name && (toks[k].text == "route" || toks[k].text == "routes" || toks[k].text == "import") &&
                   (k == 0 || t.s.find('\n', toks[k - 1].end) < toks[k].at || toks[k - 1].text == ";");
        };
        for (size_t k = 0; k < toks.size(); ++k)
        {
            if (!starts_item(k))
                continue;
            size_t e = k + 1;   // the item runs to the next one
            while (e < toks.size() && !starts_item(e))
                ++e;
            const size_t last = e - 1;
            if (toks[k].text == "routes" && k + 1 < e && toks[k + 1].name)
            {
                table_at   = toks[k].at;
                table_name = toks[k + 1].text;
                table_end  = toks[last].end;
            }
            else if (toks[k].text == "route" && k + 1 < e && toks[k + 1].name)
            {
                std::string detail;
                for (size_t j = k + 2; j <= last; ++j)
                {
                    const std::string& w = toks[j].text;
                    if (w == ";")
                        continue;
                    const bool tight = w == "," || w == ")" || w == ":" || w == "<" || w == ">" || w == "." ||
                                       w == "(" || (w == "}" && !detail.empty() && detail.back() == '{') ||
                                       (!detail.empty() && (detail.back() == '(' || detail.back() == '<' ||
                                                            detail.back() == '.' || detail.back() == ' '));
                    if (!detail.empty() && !tight)
                        detail += ' ';
                    detail += w;
                    if (w == ":")
                        detail += ' ';
                }
                Json sym = Json::Obj();
                sym.set("name", Json::Str(toks[k + 1].text))
                    .set("detail", Json::Str(detail))
                    .set("kind", Json::Num(12 /*Function*/))
                    .set("range", make_range(t, toks[k].at, toks[last].end))
                    .set("selectionRange", make_range(t, toks[k + 1].at, toks[k + 1].end));
                routes.push(sym);
            }
            k = last;
        }
        if (table_at == std::string::npos)
            return routes;   // no `routes` line: the routes alone
        Json table = Json::Obj();
        size_t end = table_end;   // the table holds every route after it
        if (!toks.empty())
            end = std::max(end, toks.back().end);
        const size_t name_at = t.s.find(table_name, table_at);
        table.set("name", Json::Str(table_name))
            .set("detail", Json::Str("routes"))
            .set("kind", Json::Num(2 /*Module*/))
            .set("range", make_range(t, table_at, end))
            .set("selectionRange", make_range(t, name_at, name_at + table_name.size()))
            .set("children", routes);
        top.push(table);
        return top;
    }

    // Completion in a .nav: its own words, never the .dil branch's. After
    // `Enum.` the enum's values; elsewhere the keywords, the parameter types,
    // the enums and structs of the imported .dil files, and the route names
    // (for `popup over`).
    void nav_completion(const Text& text, const std::string& path, const std::string& word, size_t dot, size_t wb,
                        std::map<std::string, Json>& out)
    {
        const std::vector<NavTok> toks = nav_tokens(text.s);
        // The imported files' enums and structs.
        std::vector<std::shared_ptr<File>> files;
        for (size_t k = 0; k + 1 < toks.size(); ++k)
            if (toks[k].name && toks[k].text == "import" && toks[k + 1].text.size() >= 2 && toks[k + 1].text[0] == '"')
            {
                const std::string rel = toks[k + 1].text.substr(1, toks[k + 1].text.size() - 2);
                const std::string imp =
                    (fs::u8path(path).parent_path() / fs::u8path(rel)).lexically_normal().generic_u8string();
                if (const std::shared_ptr<File> f = ast_of(parsed(imp)))
                    files.push_back(f);
            }
        if (dot != std::string::npos)
        {
            const std::string head = word.substr(0, dot);
            for (const auto& f : files)
                for (const EnumDecl& e : f->enums)
                    if (e.name == head)
                        for (const EnumItem& it : e.items)
                            out[it.name] = completion_item(it.name, 20 /*EnumMember*/, e.name);
            return;
        }
        // What came before the word decides: after `over` a route; after `->` a page (nothing known).
        const NavTok* prev = nullptr;
        for (const NavTok& tk : toks)
            if (tk.end <= wb)
                prev = &tk;
        if (prev && prev->text == "over")
        {
            for (size_t k = 0; k + 1 < toks.size(); ++k)
                if (toks[k].text == "route" && toks[k + 1].name)
                    out[toks[k + 1].text] = completion_item(toks[k + 1].text, 3 /*Function*/, "route");
            return;
        }
        static const char* const kNavKeywords[] = { "routes", "route", "import", "path", "popup", "over",
                                                    "reload", "keep", "true", "false" };
        static const char* const kNavTypes[]    = { "int", "real", "bool", "string", "color", "list<int>",
                                                    "list<string>" };
        for (const char* k : kNavKeywords)
            out[k] = completion_item(k, 14 /*Keyword*/);
        for (const char* k : kNavTypes)
            out[k] = completion_item(k, 25 /*TypeParameter*/);
        for (const auto& f : files)
        {
            for (const EnumDecl& e : f->enums)
                out[e.name] = completion_item(e.name, 13 /*Enum*/, "enum");
            for (const StructDecl& st : f->structs)
                if (!st.builtin)
                    out[st.name] = completion_item(st.name, 22 /*Struct*/, "struct");
        }
    }

    void scan_dil_files(const fs::path& dir, std::vector<std::string>& out, int depth = 0)
    {
        if (depth > 8 || out.size() > 3000)
            return;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(dir, ec))
        {
            // generic_u8string(): path::string() throws on Windows for a name
            // outside the ANSI code page, which killed every workspace/symbol
            // under such a root (dilc review 2026-10-19, L-1).
            const std::string name = e.path().filename().generic_u8string();
            if (name.empty())
                continue;
            if (e.is_directory(ec))
            {
                if (name == "build" || name == "out" || name == ".git" || name == "node_modules" ||
                    name == "third_party" || name == "target" || name[0] == '.')
                    continue;
                scan_dil_files(e.path(), out, depth + 1);
            }
            else if (e.path().extension() == ".dil")
                out.push_back(e.path().generic_u8string());
        }
    }

    Json on_workspace_symbol(const Json& params)
    {
        const std::string q = lower(params.str("query"));
        Json              out = Json::Arr();
        std::vector<std::string> files;
        std::vector<std::string> roots;
        {
            std::lock_guard<std::mutex> lock(mu_);
            roots = roots_;
        }
        for (const std::string& r : roots)
            scan_dil_files(fs::u8path(r), files);
        int count = 0;
        // A time budget, since this parses on the main thread: past it the
        // request is answered with what is in hand. The scan starts where the
        // last one stopped (wsym_cursor_, wrapping), so repeated requests
        // cover a tree that one budget's worth of parsing cannot; a budget
        // that covers everything visits every file whatever the start (dilc
        // review pass 2, 2026-10-18).
        const auto   t0     = std::chrono::steady_clock::now();
        const auto   budget = std::chrono::milliseconds(wsym_budget_ms());
        const size_t n      = files.size();
        if (wsym_cursor_ >= n)
            wsym_cursor_ = 0;
        size_t idx = wsym_cursor_;
        for (size_t visited = 0; visited < n; ++visited, idx = (idx + 1) % n)
        {
            if (count >= 300)
                break;
            if (visited > 0 && std::chrono::steady_clock::now() - t0 > budget)
                break;
            const WsymFile* wf = wsym_file(files[idx]);
            if (!wf)
                continue;
            for (const WsymEntry& e : wf->entries)
            {
                if (count >= 300)
                    break;
                if (!q.empty() && lower(e.name).find(q) == std::string::npos)
                    continue;
                Json range = Json::Obj();
                range.set("start", Json::Obj().set("line", Json::Num(e.l1)).set("character", Json::Num(e.c1)))
                    .set("end", Json::Obj().set("line", Json::Num(e.l2)).set("character", Json::Num(e.c2)));
                Json loc = Json::Obj();
                loc.set("uri", Json::Str(wf->uri)).set("range", range);
                Json s = Json::Obj();
                s.set("name", Json::Str(e.name)).set("kind", Json::Num(e.kind)).set("location", loc);
                if (!e.container.empty())
                    s.set("containerName", Json::Str(e.container));
                out.push(s);
                ++count;
            }
        }
        wsym_cursor_ = idx;   // the next request picks up here
        return out;
    }

    // workspace/symbol's own index: the names of each file and where they
    // are, not its AST and text -- keeping a Parsed per file of a 2,900-file
    // root held 1.5 GB (dilc review 2026-10-19, once L-1 let the repo root
    // scan at all). Main thread only.
    struct WsymEntry
    {
        std::string name, container;
        int         kind = 0;
        int         l1 = 0, c1 = 0, l2 = 0, c2 = 0;   // the LSP range
    };
    struct WsymFile
    {
        long long              stamp = -1;
        std::string            uri;
        std::vector<WsymEntry> entries;
    };
    std::map<std::string, WsymFile> wsym_index_;

    const WsymFile* wsym_file(const std::string& path)
    {
        const std::string key = path_key(path);
        bool              open = false;
        long long         stamp = -1;
        {
            std::lock_guard<std::mutex> lock(mu_);
            const auto it = docs_.find(key);
            if (it != docs_.end())
            {
                open  = true;
                stamp = ((long long)it->second.version << 20) ^ (long long)it->second.edits ^ (1LL << 62);
            }
        }
        if (!open)
        {
            std::error_code ec;
            const auto      mt = fs::last_write_time(fs::u8path(path), ec);
            if (ec)
                return nullptr;
            stamp = (long long)mt.time_since_epoch().count();
        }
        auto it = wsym_index_.find(key);
        if (it != wsym_index_.end() && it->second.stamp == stamp)
            return &it->second;

        // An open file through the parse cache (it is wanted anyway); one on
        // disk parsed here and let go.
        std::shared_ptr<File> f;
        Text                  text;
        if (open)
        {
            const Parsed* p = parsed(path);
            f = ast_of(p);
            if (p)
                text = p->text;
        }
        else
        {
            std::string src;
            if (!read_text(fs::u8path(path), src))
                return nullptr;
            text.set(src);
            try
            {
                Diags                    d(path);
                const std::vector<Token> toks = lex(src, d);
                f = std::make_shared<File>(parse(toks, d));
            }
            catch (...)
            {
                f.reset();
            }
        }
        WsymFile wf;
        wf.stamp = stamp;
        wf.uri   = path_to_uri(fs::absolute(fs::u8path(path)).generic_u8string());
        if (f)
        {
            auto add = [&](const std::string& name, int kind, const Loc& l, const std::string& container) {
                WsymEntry e;
                e.name      = name;
                e.kind      = kind;
                e.container = container;
                const size_t from = text.offset_of(l);
                text.position(from, e.l1, e.c1);
                text.position(token_end(text.s, from), e.l2, e.c2);
                wf.entries.push_back(std::move(e));
            };
            for (const Component& c : f->components)
            {
                if (c.imported) continue;
                add(c.name, 5, c.loc, "");
                for (const FuncDecl& fn : c.funcs) add(fn.name, 6, fn.loc, c.name);
                for (const PropDecl& pr : c.props) add(pr.name, 7, pr.loc, c.name);
                for (const CallbackDecl& cb : c.callbacks) add(cb.name, 24, cb.loc, c.name);
            }
            for (const EnumDecl& e : f->enums) if (!e.imported) add(e.name, 10, e.loc, "");
            for (const StructDecl& st : f->structs) if (!st.imported && !st.builtin) add(st.name, 23, st.loc, "");
            for (const GlobalDecl& g : f->globals) if (!g.imported) add(g.name, 3, g.loc, "");
        }
        it = wsym_index_.insert_or_assign(key, std::move(wf)).first;
        return &it->second;
    }

    //--- dispatch ------------------------------------------------------------------
    bool shutdown_    = false;
    bool initialized_ = false;
    bool snippets_    = false;   // the client's completionItem.snippetSupport

    void open_doc(const Json& td)
    {
        const std::string uri = td.str("uri");
        Doc               d;
        d.uri     = uri;
        d.path    = uri_to_path(uri);
        d.version = td.integer("version");
        d.text.set(td.str("text"));
        {
            std::lock_guard<std::mutex> lock(mu_);
            uri_of_[path_key(d.path)] = uri;
            docs_[path_key(d.path)]   = std::move(d);
        }
        // A re-open without didClose, at the same version, is new text too (L-10).
        parsed_.erase(path_key(uri_to_path(uri)));
    }

    // Whether `key` (a path_key) is among what the .dil at `path` imports, at
    // any depth. Main thread (parsed()).
    bool imports_file(const std::string& path, const std::string& key)
    {
        std::set<std::string>    seen;
        std::vector<std::string> todo{ path };
        while (!todo.empty())
        {
            const std::string p = todo.back();
            todo.pop_back();
            if (!seen.insert(path_key(p)).second || seen.size() > 2000)
                continue;
            const Parsed* parsed_p = parsed(p);
            if (!parsed_p)
                continue;
            for (const std::string& imp : parsed_p->imports)
            {
                if (path_key(imp) == key)
                    return true;
                todo.push_back(imp);
            }
        }
        return false;
    }

    static bool lists_file(const std::vector<std::string>& files, const std::string& key)
    {
        for (const std::string& f : files)
            if (path_key(f) == key)
                return true;
        return false;
    }

    // A change may reach other open files: one that imports this one (at any
    // depth), a screen whose app lists the changed .req/.qry/.nav, a .qry
    // checked `--with` it, a .nav whose app's screens changed. Only those are
    // checked again, a little after the one that changed -- every open file
    // was, which made one keystroke cost a check per tab (dilc review
    // 2026-10-19). A control's own file reaches every screen.
    void schedule_others(const std::string& changed, int delay_ms)
    {
        std::vector<std::pair<std::string, std::string>> docs;   // key, path
        std::string                                      changed_path;
        ConfigOverrides                                  ov;
        {
            std::lock_guard<std::mutex> lock(mu_);
            ov = overrides_;
            for (const auto& kv : docs_)
                if (kv.first != changed)
                    docs.emplace_back(kv.first, kv.second.path);
            const auto it = docs_.find(changed);
            changed_path  = it != docs_.end() ? it->second.path : changed;
        }
        if (docs.empty())
            return;
        const std::string cext = ext_of(changed_path);
        const bool        is_control =
            !opt_.controls_dir.empty() && changed.compare(0, path_key(opt_.controls_dir).size() + 1,
                                                          path_key(opt_.controls_dir) + "/") == 0;
        const bool known = cext == ".dil" || cext == ".req" || cext == ".qry" || cext == ".nav";
        const AppConfig ccfg = config_for(changed_path);
        for (const auto& d : docs)
        {
            const std::string ext = ext_of(d.second);
            bool              hit = !known;   // something else (a .dillint ...): everyone
            if (!hit && ext == ".dil")
            {
                hit = is_control || (cext == ".dil" && imports_file(d.second, changed));
                if (!hit)
                {
                    const AppConfig cfg = config_for(d.second);
                    hit = (cext == ".req" && lists_file(ov.set && !ov.requests.empty() ? ov.requests : cfg.requests, changed)) ||
                          (cext == ".qry" && lists_file(ov.set && !ov.queries.empty() ? ov.queries : cfg.queries, changed)) ||
                          (cext == ".nav" && lists_file(cfg.routes, changed)) ||
                          // a .nav reads the .dil it imports for its types
                          (cext == ".dil" && !cfg.routes.empty() && cfg.found && cfg.cmake == ccfg.cmake);
                }
            }
            else if (!hit && ext == ".qry" && cext == ".qry")
                hit = lists_file(ov.set && !ov.queries.empty() ? ov.queries : config_for(d.second).queries, changed);
            else if (!hit && ext == ".nav" && cext == ".dil")
            {
                const AppConfig cfg = config_for(d.second);
                hit = cfg.found ? cfg.cmake == ccfg.cmake
                                : path_key(fs::u8path(d.second).parent_path().generic_u8string()) ==
                                      path_key(fs::u8path(changed_path).parent_path().generic_u8string());
            }
            if (hit)
                schedule(d.first, delay_ms);
        }
    }

    void handle(const Json& msg)
    {
        const std::string method = msg.str("method");
        const Json*       idp    = msg.find("id");
        const Json*       params = msg.find("params");
        const Json        none   = Json::Obj();
        const Json&       pr     = params ? *params : none;

        try
        {
            // The protocol's order (dilc review 2026-10-19, L-21): nothing but
            // `initialize` (and `exit`) before it, and nothing but `exit`
            // after `shutdown`.
            if (method != "exit" && !shutdown_ && !initialized_ && method != "initialize")
            {
                if (idp)
                    respond_error(*idp, -32002, "dilc --lsp: the server is not initialized yet");
                return;
            }
            if (method != "exit" && shutdown_)
            {
                if (idp)
                    respond_error(*idp, -32600, "dilc --lsp: the server is shutting down");
                return;
            }
            if (method == "initialize")
            {
                initialized_ = true;
                if (const Json* caps = pr.find("capabilities"))
                    if (const Json* td = caps->find("textDocument"))
                        if (const Json* cp = td->find("completion"))
                            if (const Json* ci = cp->find("completionItem"))
                                snippets_ = ci->flag("snippetSupport");
                if (const Json* io = pr.find("initializationOptions"))
                {
                    std::lock_guard<std::mutex> lock(mu_);
                    if (io->t == Json::T::Obj)
                    {
                        overrides_.set        = true;
                        overrides_.style      = io->str("style");
                        overrides_.argb_colors = io->flag("argbColors");
                        overrides_.regex      = io->flag("regex");
                        overrides_.request_ns = io->str("requestNamespace");
                        overrides_.query_ns   = io->str("queryNamespace");
                        if (const Json* a = io->find("requests"))
                            for (const Json& v : a->a) overrides_.requests.push_back(v.s);
                        if (const Json* a = io->find("queries"))
                            for (const Json& v : a->a) overrides_.queries.push_back(v.s);
                        const std::string ctl = io->str("controls");
                        if (!ctl.empty())
                            opt_.controls_dir = ctl;
                    }
                }
                {
                    std::lock_guard<std::mutex> lock(mu_);
                    if (const Json* wf = pr.find("workspaceFolders"))
                        for (const Json& f : wf->a)
                            roots_.push_back(uri_to_path(f.str("uri")));
                    if (roots_.empty() && !pr.str("rootUri").empty())
                        roots_.push_back(uri_to_path(pr.str("rootUri")));
                }
                Json caps = Json::Obj();
                Json sync = Json::Obj();
                sync.set("openClose", Json::Bool(true)).set("change", Json::Num(1))
                    .set("save", Json::Obj().set("includeText", Json::Bool(false)));
                caps.set("textDocumentSync", sync);
                Json comp = Json::Obj();
                comp.set("triggerCharacters", Json::Arr().push(Json::Str(".")).push(Json::Str(":")));
                comp.set("resolveProvider", Json::Bool(false));
                caps.set("completionProvider", comp);
                caps.set("hoverProvider", Json::Bool(true));
                caps.set("definitionProvider", Json::Bool(true));
                caps.set("documentSymbolProvider", Json::Bool(true));
                caps.set("workspaceSymbolProvider", Json::Bool(true));
                caps.set("documentFormattingProvider", Json::Bool(true));
                Json info = Json::Obj();
                info.set("name", Json::Str("dilc")).set("version", Json::Str("1.0"));
                Json res = Json::Obj();
                res.set("capabilities", caps).set("serverInfo", info);
                if (idp) respond(*idp, res);
                return;
            }
            if (method == "initialized" || method == "$/cancelRequest" || method == "workspace/didChangeConfiguration" ||
                method == "workspace/didChangeWatchedFiles")
                return;
            if (method == "shutdown")
            {
                shutdown_ = true;
                if (idp) respond(*idp, Json::Null());
                return;
            }
            if (method == "exit")
            {
                {
                    std::lock_guard<std::mutex> lock(mu_);
                    stop_ = true;
                }
                kill_child_.store(true);   // a hung --check must not hold the exit
                work_cv_.notify_all();
                return;
            }
            if (method == "textDocument/didOpen")
            {
                if (const Json* td = pr.find("textDocument"))
                {
                    open_doc(*td);
                    const std::string key = path_key(uri_to_path(td->str("uri")));
                    schedule(key, 0);
                    // An unsaved buffer opened (a restored session) is what its
                    // importers read from now on.
                    bool dirty = false;
                    {
                        std::lock_guard<std::mutex> lock(mu_);
                        const auto it = docs_.find(key);
                        std::string disk;
                        dirty = it != docs_.end() &&
                                (!read_text(fs::u8path(it->second.path), disk) || disk != it->second.text.s);
                    }
                    if (dirty)
                        schedule_others(key, 900);
                }
                return;
            }
            if (method == "textDocument/didChange")
            {
                const Json* td = pr.find("textDocument");
                const Json* ch = pr.find("contentChanges");
                if (td && ch && !ch->a.empty())
                {
                    const std::string key = path_key(uri_to_path(td->str("uri")));
                    {
                        std::lock_guard<std::mutex> lock(mu_);
                        auto it = docs_.find(key);
                        if (it != docs_.end())
                        {
                            for (const Json& change : ch->a)
                            {
                                const Json* range = change.find("range");
                                if (!range)
                                {
                                    // Full sync, as advertised: the change is the whole text.
                                    it->second.text.set(change.str("text"));
                                    continue;
                                }
                                // A range-shaped change from a client that sends
                                // increments anyway: splice it in -- taking the
                                // fragment for the whole file silently corrupted
                                // the buffer (dilc review pass 2, 2026-10-18).
                                // offset() clamps both ends itself: a line one
                                // past the last means the end of the text.
                                const Json* st = range->find("start");
                                const Json* en = range->find("end");
                                Text&       t  = it->second.text;
                                size_t      from = t.offset(st ? st->integer("line") : 0,
                                                            st ? std::max(0, st->integer("character")) : 0);
                                size_t      to   = t.offset(en ? en->integer("line") : 0,
                                                            en ? std::max(0, en->integer("character")) : 0);
                                if (to < from)
                                    std::swap(from, to);
                                std::string spliced = t.s;
                                spliced.replace(from, to - from, change.str("text"));
                                t.set(std::move(spliced));
                            }
                            ++it->second.edits;
                            it->second.version = td->integer("version");
                        }
                    }
                    schedule(key, 350);
                    schedule_others(key, 900);
                }
                return;
            }
            if (method == "textDocument/didSave")
            {
                if (const Json* td = pr.find("textDocument"))
                {
                    const std::string key = path_key(uri_to_path(td->str("uri")));
                    schedule(key, 0);
                    schedule_others(key, 300);
                }
                return;
            }
            if (method == "textDocument/didClose")
            {
                if (const Json* td = pr.find("textDocument"))
                {
                    const std::string key = path_key(uri_to_path(td->str("uri")));
                    {
                        std::lock_guard<std::mutex> lock(mu_);
                        docs_.erase(key);
                        results_.erase(key);
                        pending_.erase(key);
                    }
                    parsed_.erase(key);
                    // The closed file is told where it stands: an empty list,
                    // or what the screens still open say of it as an import.
                    publish_all(key);
                    // Its unsaved text was what the files around it read.
                    schedule_others(key, 300);
                }
                return;
            }
            if (!idp)
                return;   // an unknown notification
            if (method == "textDocument/completion")
            {
                respond(*idp, on_completion(pr));
                return;
            }
            if (method == "textDocument/hover")
            {
                respond(*idp, on_hover(pr));
                return;
            }
            if (method == "textDocument/definition")
            {
                respond(*idp, on_definition(pr));
                return;
            }
            if (method == "textDocument/documentSymbol")
            {
                respond(*idp, on_document_symbol(pr));
                return;
            }
            if (method == "textDocument/formatting")
            {
                Json edits = Json::Arr();
                std::string text;
                std::string path;
                {
                    std::lock_guard<std::mutex> lock(mu_);
                    if (const Json* td = pr.find("textDocument"))
                        if (Doc* d = doc_for_uri(td->str("uri")))
                        {
                            text = d->text.s;
                            path = d->path;
                        }
                }
                const std::string ext = ext_of(path);
                if (!path.empty() && (ext == ".dil" || ext == ".req" || ext == ".qry" || ext == ".nav"))
                {
                    const std::string formatted =
                        format_text(text, format_kind_of(path), format_options_for(path));
                    if (formatted != text)
                    {
                        Text t;
                        t.set(text);
                        Json e = Json::Obj();
                        e.set("range", make_range(t, 0, text.size())).set("newText", Json::Str(formatted));
                        edits.push(e);
                    }
                }
                respond(*idp, edits);
                return;
            }
            if (method == "workspace/symbol")
            {
                respond(*idp, on_workspace_symbol(pr));
                return;
            }
            respond_error(*idp, -32601, "method not found: " + method);
        }
        catch (const std::exception& e)
        {
            if (idp)
                respond_error(*idp, -32603, std::string("dilc --lsp: ") + e.what());
        }
    }
};

int Server::run()
{
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    dilc_ = self_path(opt_.self);
    // The probes' stand-in for a child that dies without a word (a crashing
    // dilc is not something to keep around): --lsp-child names the program
    // the checks run instead of this one.
    if (!opt_.child.empty())
        dilc_ = opt_.child;

    sweep_stale_tmp_dirs();

    std::thread rd([in = in_] { reader(in); });
    std::thread wk([this] { worker(); });

    for (;;)
    {
        std::string              body;
        std::vector<std::string> problems;
        {
            std::unique_lock<std::mutex> lock(in_->mu);
            in_->cv.wait(lock, [&] { return !in_->bodies.empty() || !in_->problems.empty() || in_->eof; });
            problems.assign(in_->problems.begin(), in_->problems.end());
            in_->problems.clear();
            if (in_->bodies.empty() && problems.empty())
                break;
            if (!in_->bodies.empty())
            {
                body = std::move(in_->bodies.front());
                in_->bodies.pop_front();
            }
        }
        for (const std::string& pr : problems)
            log(pr);
        if (body.empty() && !problems.empty())
            continue;
        Json        msg;
        JsonParser  p(body);
        if (!p.parse(msg))
        {
            // JSON-RPC's Parse error, with a null id (dilc review 2026-10-19, L-21).
            respond_error(Json::Null(), -32700, "dilc --lsp: the message is not JSON (or nests too deeply)");
            continue;
        }
        if (msg.t == Json::T::Arr)
        {
            // A batch: each element on its own; an empty one is an invalid request.
            if (msg.a.empty())
                respond_error(Json::Null(), -32600, "dilc --lsp: an empty batch");
            for (const Json& m : msg.a)
                handle(m);
        }
        else
            handle(msg);
        bool stop;
        {
            std::lock_guard<std::mutex> lock(mu_);
            stop = stop_;
        }
        if (stop)
            break;
    }

    {
        std::lock_guard<std::mutex> lock(mu_);
        stop_ = true;
    }
    // The worker may be waiting on a `dilc --check` child: killing it bounds
    // the join (dilc review pass 2, 2026-10-18).
    kill_child_.store(true);
    work_cv_.notify_all();
    wk.join();
    // The reader may be blocked in fgetc; the process is ending, so let it go.
    rd.detach();

    std::error_code ec;
    fs::remove_all(fs::u8path(tmp_dir()), ec);
    return shutdown_ ? 0 : 1;
}

} // namespace

int lsp_main(const LspOptions& opt)
{
    Server s(opt);
    return s.run();
}

// dilc --check-app [--all] <file|dir>...: --check on each, against the options
// its app's CMakeLists.txt gives; --all (or a directory) takes every .dil, .req
// and .qry the app lists.
int check_app_main(const LspOptions& given, const std::vector<std::string>& args)
{
    LspOptions               opt = given;
    bool                     all = false;
    std::vector<std::string> targets;
    for (size_t i = 0; i < args.size(); ++i)
    {
        const std::string& a = args[i];
        if (a == "--all")
            all = true;
        else if (a == "--lint")
            opt.lint = true;
        else if ((a == "--controls" || a == "--style") && i + 1 < args.size())
            (a == "--controls" ? opt.controls_dir : opt.default_style) = args[++i];
        else if (a.compare(0, 2, "--") == 0)
        {
            std::cerr << "dilc --check-app: unknown option " << a << "\n";
            return 2;
        }
        else
            targets.push_back(a);
    }
    if (targets.empty())
    {
        std::cerr << "usage: dilc --check-app [--all] [--lint] [--controls <dir>] [--style <name>] <file|dir>...\n";
        return 2;
    }
    const std::string self = self_path(opt.self);
    std::vector<std::string> files;
    std::set<std::string>    seen;
    auto add = [&](const std::string& f) {
        if (seen.insert(path_key(f)).second)
            files.push_back(f);
    };
    std::error_code ec;
    for (const std::string& t : targets)
    {
        const fs::path p = fs::u8path(t);
        const bool     dir = fs::is_directory(p, ec) || p.filename() == "CMakeLists.txt";
        if (!dir && !all)
        {
            add(fs::absolute(p).generic_u8string());
            continue;
        }
        const fs::path base = fs::is_directory(p, ec) ? p : p.parent_path();
        const AppConfig cfg = discover_config((fs::absolute(base) / "x").generic_u8string(), opt.default_style, nullptr);
        if (!cfg.found)
        {
            std::cerr << "dilc: no dil_app() CMakeLists.txt at or above " << t << "\n";
            return 2;
        }
        for (const std::string& f : cfg.dil_files) add(f);
        for (const std::string& f : cfg.requests) add(f);
        for (const std::string& f : cfg.queries) add(f);
        for (const std::string& f : cfg.routes) add(f);
    }

    int bad     = 0;
    int checked = 0;   // the files run, not every word the list held (L-12)
    for (const std::string& f : files)
    {
        const std::string ext = ext_of(f);
        if (ext != ".dil" && ext != ".req" && ext != ".qry" && ext != ".nav")
            continue;
        ++checked;
        const AppConfig cfg = discover_config(f, opt.default_style, nullptr);
        std::string     output;
        int             code = 0;
        if (!run_process(build_check_args(opt, self, f, cfg, ConfigOverrides()), output, code))
        {
            std::cerr << "dilc: could not run " << self << "\n";
            return 2;
        }
        if (code != 0 || !output.empty())
            std::cout << output;
        if (code != 0)
            ++bad;
    }
    std::cout << "dilc: checked " << checked << " file(s), " << bad << " with errors\n";
    return bad ? 1 : 0;
}

} // namespace dilc
