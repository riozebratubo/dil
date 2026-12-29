// dil::json -- the value, the parser and the printer.
//
// One translation unit, so an app that never mentions dil::json keeps none of
// it after --gc-sections, and one that mentions it gets the whole small thing.
//
// The parser is a recursive descent over the text with no tokeniser in front
// of it: JSON's grammar is small enough that a token would be a needless copy
// of what the pointer is already looking at. It never throws and never
// allocates for anything but the values it is building -- a number's digits go
// through one scratch string that is reused for the whole parse.
//
// Depth is counted rather than trusted. The recursion is the stack, so
// Options::max_depth is what stands between a document and it.

#include "dil/json/dil_json.h"
#include "dil/json/dil_json_access.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unordered_map>

namespace dil {
namespace json {

//-----------------------------------------------------------------------------
// Odds and ends
//-----------------------------------------------------------------------------

const char* type_name(Type t)
{
    switch (t)
    {
    case Type::Null:   return "null";
    case Type::Bool:   return "bool";
    case Type::Int:    return "int";
    case Type::Double: return "double";
    case Type::String: return "string";
    case Type::Array:  return "array";
    default:           return "object";
    }
}

std::string Error::summary() const
{
    if (message.empty())
        return std::string();

    char at[32];
    snprintf(at, sizeof at, "%d:%d: ", line, column);
    return std::string(at) + message;
}

// NaN is not equal to itself; an infinity minus itself is NaN. Neither has a
// JSON spelling, and this is the whole of what <cmath> would have been used
// for.
static bool finite_(double d) { return d == d && (d - d) == 0.0; }

// What a missing key reads as, and the empty containers a scalar's size() and
// members() answer with. Namespace scope rather than function-local statics
// because the runtime is built -fno-threadsafe-statics: these are built once,
// before main, by whatever thread has not started yet.
static const Value           g_null;
static const Value::Members  g_no_members;
static const Value::Array    g_no_elements;
static const std::string     g_no_string;

const Value& Value::null() { return g_null; }

Value object()
{
    Value v;
    v.make_object();
    return v;
}

Value array()
{
    Value v;
    v.make_array();
    return v;
}

//-----------------------------------------------------------------------------
// Reading a value
//-----------------------------------------------------------------------------

bool Value::to_bool(bool def) const
{
    switch (t_)
    {
    case Type::Bool:   return u_.b;
    case Type::Int:    return u_.i != 0;
    case Type::Double: return u_.d != 0.0;
    default:           return def;
    }
}

int64_t Value::to_int(int64_t def) const
{
    switch (t_)
    {
    case Type::Bool:   return u_.b ? 1 : 0;
    case Type::Int:    return u_.i;
    case Type::Double:
        // Out of int64's range the cast is undefined; clamped instead, which
        // is what every platform's saturating conversion would say.
        if (!(u_.d == u_.d))
            return def;
        if (u_.d >= 9223372036854775807.0)
            return INT64_MAX;
        if (u_.d <= -9223372036854775808.0)
            return INT64_MIN;
        return (int64_t)u_.d;
    default:           return def;
    }
}

double Value::to_double(double def) const
{
    switch (t_)
    {
    case Type::Bool:   return u_.b ? 1.0 : 0.0;
    case Type::Int:    return (double)u_.i;
    case Type::Double: return u_.d;
    default:           return def;
    }
}

std::string Value::to_string(const std::string& def) const
{
    return t_ == Type::String ? s_ : def;
}

const std::string& Value::str() const { return t_ == Type::String ? s_ : g_no_string; }

size_t Value::size() const
{
    if (t_ == Type::Array)
        return a_.size();
    if (t_ == Type::Object)
        return o_.size();
    return 0;
}

const Value* Value::find_(const char* key) const
{
    if (t_ != Type::Object || !key)
        return nullptr;

    // Backwards: a duplicate key is what the last one says, which is what a
    // browser's JSON.parse() leaves behind, and it is the one set() replaces.
    if (idx_ && idx_->size() == o_.size())
    {
        const auto it = idx_->find(key);
        return it == idx_->end() ? nullptr : &o_[it->second].second;
    }
    const size_t len = strlen(key);
    for (size_t n = o_.size(); n > 0; --n)
    {
        const Member& m = o_[n - 1];
        if (m.first.size() == len && memcmp(m.first.data(), key, len) == 0)
            return &m.second;
    }
    return nullptr;
}

const Value& Value::operator[](const char* key) const
{
    const Value* v = find_(key);
    return v ? *v : g_null;
}

const Value& Value::operator[](size_t index) const
{
    if (t_ == Type::Array && index < a_.size())
        return a_[index];
    return g_null;
}

bool Value::has(const std::string& key) const { return find_(key.c_str()) != nullptr; }

const Value::Members& Value::members() const
{
    return t_ == Type::Object ? o_ : g_no_members;
}

const Value* Value::begin() const
{
    return t_ == Type::Array ? a_.data() : g_no_elements.data();
}

const Value* Value::end() const
{
    return t_ == Type::Array ? a_.data() + a_.size() : g_no_elements.data();
}

//-----------------------------------------------------------------------------
// Building one
//-----------------------------------------------------------------------------

Value& Value::make_object()
{
    if (t_ != Type::Object)
    {
        clear();
        t_ = Type::Object;
    }
    return *this;
}

Value& Value::make_array()
{
    if (t_ != Type::Array)
    {
        clear();
        t_ = Type::Array;
    }
    return *this;
}

Value& Value::operator[](const char* key)
{
    make_object();

    const char*  k   = key ? key : "";
    const size_t len = strlen(k);

    // Big enough to want the index, and none that fits: made now.
    if ((!idx_ || idx_->size() != o_.size()) && o_.size() >= kIndexFrom)
    {
        idx_.reset(new KeyIndex);
        idx_->reserve(o_.size() * 2);
        for (size_t i = 0; i < o_.size(); ++i)
            (*idx_)[o_[i].first] = i;   // a duplicate: the last one, as the scan finds
        if (idx_->size() != o_.size())
            idx_.reset();               // duplicates (none come from Value itself): scan
    }
    if (idx_)
    {
        std::string name(k, len);
        const auto  it = idx_->find(name);
        if (it != idx_->end())
            return o_[it->second].second;
        idx_->emplace(name, o_.size());
        o_.push_back(Member(std::move(name), Value()));
        return o_.back().second;
    }

    for (size_t n = o_.size(); n > 0; --n)
    {
        Member& m = o_[n - 1];
        if (m.first.size() == len && memcmp(m.first.data(), k, len) == 0)
            return m.second;
    }

    o_.push_back(Member(std::string(k, len), Value()));
    return o_.back().second;
}

Value& Value::operator[](size_t index)
{
    make_array();
    if (index >= a_.size())
        a_.resize(index + 1);
    return a_[index];
}

Value& Value::set(const std::string& key, Value v)
{
    (*this)[key.c_str()] = std::move(v);
    return *this;
}

Value& Value::push_back(Value v)
{
    make_array();
    a_.push_back(std::move(v));
    return *this;
}

bool Value::remove(const std::string& key)
{
    if (t_ != Type::Object)
        return false;

    // Places move up behind an erased member: the index is made again by the
    // next change that wants it.
    idx_.reset();
    bool gone = false;
    for (size_t n = o_.size(); n > 0; --n)
    {
        if (o_[n - 1].first == key)
        {
            o_.erase(o_.begin() + (ptrdiff_t)(n - 1));
            gone = true;
        }
    }
    return gone;
}

void Value::clear()
{
    t_  = Type::Null;
    u_  = Scalar{};
    s_.clear();
    a_.clear();
    o_.clear();
    idx_.reset();
}

void Value::reserve(size_t n)
{
    if (t_ == Type::Object)
        o_.reserve(n);
    else
        make_array().a_.reserve(n);
}

//-----------------------------------------------------------------------------
// Printing
//-----------------------------------------------------------------------------

static void escape_into(const std::string& s, std::string& out)
{
    out += '"';
    for (size_t i = 0; i < s.size(); ++i)
    {
        const unsigned char c = (unsigned char)s[i];
        switch (c)
        {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20)
            {
                // The only characters JSON insists on escaping beyond the
                // seven above. Everything from here up, UTF-8 included, goes
                // out as the bytes that came in.
                char u[8];
                snprintf(u, sizeof u, "\\u%04x", c);
                out += u;
            }
            else
            {
                out += (char)c;
            }
            break;
        }
    }
    out += '"';
}

std::string quote(const std::string& utf8)
{
    std::string out;
    out.reserve(utf8.size() + 2);
    escape_into(utf8, out);
    return out;
}

// The shortest text that reads back as this very double: 15 significant
// digits if they are enough, 17 if they are not -- which is the widest a
// double ever needs. A whole number keeps a ".0" so that what was a double
// parses back as one rather than as an int.
static void print_double(double d, std::string& out)
{
    if (!finite_(d))
    {
        out += "null";
        return;
    }

    char buf[40];
    for (int prec = 15; prec <= 17; ++prec)
    {
        snprintf(buf, sizeof buf, "%.*g", prec, d);
        if (reread_printed_(buf) == d)
            break;
    }

    // '.' for the decimal point whatever the locale printf follows
    // (dil_json_access.h): "1,5" is not JSON.
    std::string text = buf;
    json_decimal_point_(text);
    out += text;
    if (!strpbrk(text.c_str(), ".eE"))
        out += ".0";
}

static void newline_into(std::string& out, int indent, int level)
{
    out += '\n';
    out.append((size_t)(indent * level), ' ');
}

static void dump_value(const Value& v, std::string& out, int indent, int level)
{
    switch (v.type())
    {
    case Type::Null:   out += "null"; return;
    case Type::Bool:   out += v.to_bool() ? "true" : "false"; return;
    case Type::Int:
    {
        char buf[24];
        snprintf(buf, sizeof buf, "%lld", (long long)v.to_int());
        out += buf;
        return;
    }
    case Type::Double: print_double(v.to_double(), out); return;
    case Type::String: escape_into(v.str(), out); return;

    case Type::Array:
    {
        if (v.empty())
        {
            out += "[]";
            return;
        }
        out += '[';
        bool first = true;
        for (const Value& e : v)
        {
            if (!first)
                out += ',';
            first = false;
            if (indent > 0)
                newline_into(out, indent, level + 1);
            dump_value(e, out, indent, level + 1);
        }
        if (indent > 0)
            newline_into(out, indent, level);
        out += ']';
        return;
    }

    default:
    {
        if (v.empty())
        {
            out += "{}";
            return;
        }
        out += '{';
        bool first = true;
        for (const Value::Member& m : v.members())
        {
            if (!first)
                out += ',';
            first = false;
            if (indent > 0)
                newline_into(out, indent, level + 1);
            escape_into(m.first, out);
            out += ':';
            if (indent > 0)
                out += ' ';
            dump_value(m.second, out, indent, level + 1);
        }
        if (indent > 0)
            newline_into(out, indent, level);
        out += '}';
        return;
    }
    }
}

void Value::dump_to(std::string& out, int indent) const { dump_value(*this, out, indent, 0); }

std::string Value::dump(int indent) const
{
    std::string out;
    dump_to(out, indent);
    return out;
}

//-----------------------------------------------------------------------------
// Parsing
//-----------------------------------------------------------------------------

namespace {

// Where a UTF-8 code point goes, and what it costs.
void encode_utf8(unsigned cp, std::string& out)
{
    if (cp < 0x80)
    {
        out += (char)cp;
    }
    else if (cp < 0x800)
    {
        out += (char)(0xc0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3f));
    }
    else if (cp < 0x10000)
    {
        out += (char)(0xe0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
    else
    {
        out += (char)(0xf0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3f));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
}

int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

struct Parser
{
    const char*    text;
    const char*    p;
    const char*    end;
    const Options& opt;
    Error*         err;
    int            depth = 0;
    std::string    scratch;     // one number's digits, reused for the whole parse

    Parser(const char* t, size_t n, const Options& o, Error* e)
        : text(t), p(t), end(t + n), opt(o), err(e)
    {}

    //-- saying where it went wrong ------------------------------------------

    bool fail(const char* message, const char* at = nullptr)
    {
        if (!err || !err->message.empty())
            return false;

        const char* where = at ? at : p;
        if (where > end)
            where = end;

        int line = 1, column = 1;
        for (const char* q = text; q < where; ++q)
        {
            if (*q == '\n') { ++line; column = 1; }
            else            { ++column; }
        }

        err->line    = line;
        err->column  = column;
        err->offset  = (size_t)(where - text);
        err->message = message;
        return false;
    }

    //-- the text ------------------------------------------------------------

    bool at_end() const { return p >= end; }
    char peek() const { return p < end ? *p : '\0'; }

    // Space, and the comments Options may have allowed. Returns false only
    // when a comment was opened and not closed.
    bool skip_space()
    {
        for (;;)
        {
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
                ++p;

            if (!opt.comments || p + 1 >= end || *p != '/')
                return true;

            if (p[1] == '/')
            {
                p += 2;
                while (p < end && *p != '\n')
                    ++p;
            }
            else if (p[1] == '*')
            {
                const char* open = p;
                p += 2;
                for (;;)
                {
                    if (p + 1 >= end)
                    {
                        p = end;
                        return fail("unterminated comment", open);
                    }
                    if (p[0] == '*' && p[1] == '/')
                    {
                        p += 2;
                        break;
                    }
                    ++p;
                }
            }
            else
            {
                return true;
            }
        }
    }

    //-- the pieces ----------------------------------------------------------

    bool literal(const char* word, Value v, Value& out)
    {
        const size_t n = strlen(word);
        if ((size_t)(end - p) < n || memcmp(p, word, n) != 0)
            return fail("not a value");
        p += n;
        out = std::move(v);
        return true;
    }

    bool string_(std::string& out)
    {
        ++p;   // the opening quote
        out.clear();

        for (;;)
        {
            if (p >= end)
                return fail("unterminated string");

            const unsigned char c = (unsigned char)*p;

            if (c == '"')
            {
                ++p;
                return true;
            }

            if (c == '\\')
            {
                if (++p >= end)
                    return fail("unterminated string");
                if (!escape(out))
                    return false;
                continue;
            }

            if (c < 0x20)
                return fail("a control character in a string must be escaped");

            if (c < 0x80)
            {
                out += (char)c;
                ++p;
                continue;
            }

            if (!utf8(out))
                return false;
        }
    }

    // What follows a backslash.
    bool escape(std::string& out)
    {
        const char c = *p++;
        switch (c)
        {
        case '"':  out += '"';  return true;
        case '\\': out += '\\'; return true;
        case '/':  out += '/';  return true;
        case 'b':  out += '\b'; return true;
        case 'f':  out += '\f'; return true;
        case 'n':  out += '\n'; return true;
        case 'r':  out += '\r'; return true;
        case 't':  out += '\t'; return true;
        case 'u':  break;
        default:   return fail("unknown escape", p - 2);
        }

        unsigned cp = 0;
        if (!hex4(cp))
            return false;

        // A character outside the basic plane is written as two escapes, and
        // half of one is a broken string rather than something to pass on.
        if (cp >= 0xd800 && cp <= 0xdbff)
        {
            if (p + 1 >= end || p[0] != '\\' || p[1] != 'u')
                return fail("a high surrogate with no low surrogate after it");
            p += 2;

            unsigned low = 0;
            if (!hex4(low))
                return false;
            if (low < 0xdc00 || low > 0xdfff)
                return fail("a high surrogate followed by something that is not a low one");

            cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
        }
        else if (cp >= 0xdc00 && cp <= 0xdfff)
        {
            return fail("a low surrogate with no high surrogate before it");
        }

        encode_utf8(cp, out);
        return true;
    }

    bool hex4(unsigned& cp)
    {
        if (end - p < 4)
            return fail("a \\u escape needs four hex digits");

        cp = 0;
        for (int i = 0; i < 4; ++i)
        {
            const int d = hex_digit(p[i]);
            if (d < 0)
                return fail("a \\u escape needs four hex digits");
            cp = (cp << 4) | (unsigned)d;
        }
        p += 4;
        return true;
    }

    // A UTF-8 sequence, checked rather than copied: the length the lead byte
    // promises, continuation bytes that really are continuations, no overlong
    // spelling, nothing above U+10FFFF and nothing in the surrogate range.
    bool utf8(std::string& out)
    {
        const unsigned char c = (unsigned char)*p;

        int      n  = 0;
        unsigned cp = 0;
        if ((c & 0xe0) == 0xc0) { n = 1; cp = c & 0x1fu; }
        else if ((c & 0xf0) == 0xe0) { n = 2; cp = c & 0x0fu; }
        else if ((c & 0xf8) == 0xf0) { n = 3; cp = c & 0x07u; }
        else return fail("a string is not valid UTF-8");

        if (end - p < n + 1)
            return fail("a string is not valid UTF-8");

        for (int i = 1; i <= n; ++i)
        {
            const unsigned char k = (unsigned char)p[i];
            if ((k & 0xc0) != 0x80)
                return fail("a string is not valid UTF-8");
            cp = (cp << 6) | (k & 0x3fu);
        }

        const unsigned least[4] = {0, 0x80, 0x800, 0x10000};
        if (cp < least[n] || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            return fail("a string is not valid UTF-8");

        out.append(p, (size_t)(n + 1));
        p += n + 1;
        return true;
    }

    // RFC 8259's grammar exactly: no leading +, no leading zeros, digits on
    // both sides of a point, and an exponent that has some.
    bool number(Value& out)
    {
        const char* start = p;

        if (peek() == '-')
            ++p;

        if (at_end())
            return fail("not a number", start);

        if (*p == '0')
        {
            ++p;
        }
        else if (*p >= '1' && *p <= '9')
        {
            while (p < end && *p >= '0' && *p <= '9')
                ++p;
        }
        else
        {
            return fail("not a number", start);
        }

        bool whole = true;

        if (p < end && *p == '.')
        {
            whole = false;
            ++p;
            if (p >= end || *p < '0' || *p > '9')
                return fail("a decimal point with no digits after it");
            while (p < end && *p >= '0' && *p <= '9')
                ++p;
        }

        if (p < end && (*p == 'e' || *p == 'E'))
        {
            whole = false;
            ++p;
            if (p < end && (*p == '+' || *p == '-'))
                ++p;
            if (p >= end || *p < '0' || *p > '9')
                return fail("an exponent with no digits after it");
            while (p < end && *p >= '0' && *p <= '9')
                ++p;
        }

        scratch.assign(start, (size_t)(p - start));

        if (whole)
        {
            errno = 0;
            char*           stop = nullptr;
            const long long i    = strtoll(scratch.c_str(), &stop, 10);
            if (errno != ERANGE && stop == scratch.c_str() + scratch.size())
            {
                out = Value((long long)i);
                return true;
            }
            // Too big for an int64: it is a double now, and says so, rather
            // than being clamped to something the server never sent.
        }

        out = Value(parse_double_(scratch));
        return true;
    }

    //-- a value -------------------------------------------------------------

    bool value(Value& out)
    {
        if (!skip_space())
            return false;
        if (at_end())
            return fail("the text ended where a value was expected");

        switch (*p)
        {
        case '{': return object_(out);
        case '[': return array_(out);
        case '"':
        {
            std::string s;
            if (!string_(s))
                return false;
            out = Value(std::move(s));
            return true;
        }
        case 't': return literal("true", Value(true), out);
        case 'f': return literal("false", Value(false), out);
        case 'n': return literal("null", Value(), out);
        default:  return number(out);
        }
    }

    bool object_(Value& out)
    {
        if (++depth > opt.max_depth)
            return fail("too deeply nested");

        out.make_object();
        ++p;   // '{'

        if (!skip_space())
            return false;
        if (peek() == '}')
        {
            ++p;
            --depth;
            return true;
        }

        // A duplicate name replaces the member already there, as set() does;
        // found by a scan while the object is small, and through an index
        // once it is not, so a map of thousands of ids is not quadratic.
        Value::Members&                         ms = ParseAccess::members(out);
        std::unordered_map<std::string, size_t> index;
        bool                                    indexed = false;
        constexpr size_t                        kScanUpTo = 16;

        for (;;)
        {
            if (!skip_space())
                return false;
            if (peek() != '"')
                return fail("a member's name must be a string");

            std::string key;
            if (!string_(key))
                return false;

            if (!skip_space())
                return false;
            if (peek() != ':')
                return fail("expected ':' after a member's name");
            ++p;

            Value v;
            if (!value(v))
                return false;

            size_t at = (size_t)-1;
            if (!indexed && ms.size() >= kScanUpTo)
            {
                index.reserve(ms.size() * 2);
                for (size_t i = 0; i < ms.size(); ++i)
                    index[ms[i].first] = i;
                indexed = true;
            }
            if (indexed)
            {
                const auto it = index.find(key);
                if (it != index.end())
                    at = it->second;
            }
            else
            {
                for (size_t n = ms.size(); n > 0; --n)
                    if (ms[n - 1].first == key)
                    {
                        at = n - 1;
                        break;
                    }
            }
            if (at != (size_t)-1)
                ms[at].second = std::move(v);
            else
            {
                if (indexed)
                    index.emplace(key, ms.size());
                ms.emplace_back(std::move(key), std::move(v));
            }

            if (!skip_space())
                return false;

            if (peek() == ',')
            {
                ++p;
                if (!skip_space())
                    return false;
                if (peek() == '}' && opt.trailing_commas)
                {
                    ++p;
                    --depth;
                    if (indexed)
                        ParseAccess::adopt_index(out, std::move(index));
                    return true;
                }
                continue;
            }

            if (peek() == '}')
            {
                ++p;
                --depth;
                if (indexed)
                    ParseAccess::adopt_index(out, std::move(index));
                return true;
            }

            return fail("expected ',' or '}'");
        }
    }

    bool array_(Value& out)
    {
        if (++depth > opt.max_depth)
            return fail("too deeply nested");

        out.make_array();
        ++p;   // '['

        if (!skip_space())
            return false;
        if (peek() == ']')
        {
            ++p;
            --depth;
            return true;
        }

        for (;;)
        {
            Value v;
            if (!value(v))
                return false;
            out.push_back(std::move(v));

            if (!skip_space())
                return false;

            if (peek() == ',')
            {
                ++p;
                if (!skip_space())
                    return false;
                if (peek() == ']' && opt.trailing_commas)
                {
                    ++p;
                    --depth;
                    return true;
                }
                continue;
            }

            if (peek() == ']')
            {
                ++p;
                --depth;
                return true;
            }

            return fail("expected ',' or ']'");
        }
    }
};

} // namespace

bool parse(const char* text, size_t length, Value& out, Error* err, const Options& options)
{
    out.clear();
    if (err)
        *err = Error();

    if (!text)
        length = 0;

    // A file written on this machine may well start with one, and it is not
    // part of the document.
    if (length >= 3 && (unsigned char)text[0] == 0xef && (unsigned char)text[1] == 0xbb &&
        (unsigned char)text[2] == 0xbf)
    {
        text += 3;
        length -= 3;
    }

    Parser ps(text, length, options, err);

    if (!ps.value(out))
    {
        out.clear();
        return false;
    }

    if (!ps.skip_space())
    {
        out.clear();
        return false;
    }

    if (!ps.at_end())
    {
        ps.fail("there is more text after the value");
        out.clear();
        return false;
    }

    return true;
}

bool parse(const std::string& text, Value& out, Error* err, const Options& options)
{
    return parse(text.data(), text.size(), out, err, options);
}

} // namespace json
} // namespace dil
