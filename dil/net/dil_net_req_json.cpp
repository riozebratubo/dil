// dil::net::req::map -- the reading half of a compiled `result json ...`.
//
// The walking is the generated code's; what is here is everything that does
// not depend on the .req: the parse, the JSON Pointer lookup, and one reader
// per declared type. Small on purpose, and a translation unit of its own, so
// that a .req whose results are all `string` or `bytearray` links no JSON.
//
// Nothing here throws.

#include "dil/net/dil_net_req_json.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace dil {
namespace net {
namespace req {
namespace map {

//-----------------------------------------------------------------------------
// What went wrong
//-----------------------------------------------------------------------------

void missing(Ctx& ctx, const char* where)
{
    ctx.fail(Failure::MissingMember,
             std::string(where ? where : "?") + " is not in the answer, and has no default");
}

void absent(Ctx& ctx, const char* where)
{
    ctx.fail(Failure::MissingMember, std::string(where ? where : "?") + " is not in the answer");
}

void apply(Outcome& o, const Ctx& ctx)
{
    if (ctx.ok())
        return;

    // An answer that arrived and would not map is not a success -- but the
    // status, the headers and the timings stay exactly what they were, and so
    // does the raw body, which is the only thing left to look at.
    o.success = false;
    o.failure = ctx.why;
    o.message = ctx.message;
}

//-----------------------------------------------------------------------------
// The document
//-----------------------------------------------------------------------------

bool parse(const std::string& body, ::dil::json::Value& out, Ctx& ctx)
{
    ::dil::json::Error err;
    if (::dil::json::parse(body, out, &err))
        return true;

    ctx.fail(Failure::BadJson, err.summary());
    return false;
}

namespace {

// One step of a JSON Pointer: "~1" is '/', "~0" is '~', and nothing else is
// escaped.
std::string unescape(const char* at, size_t n)
{
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i)
    {
        if (at[i] == '~' && i + 1 < n)
        {
            if (at[i + 1] == '1') { out += '/'; ++i; continue; }
            if (at[i + 1] == '0') { out += '~'; ++i; continue; }
        }
        out += at[i];
    }
    return out;
}

bool all_digits(const std::string& s)
{
    if (s.empty())
        return false;
    for (char c : s)
        if (c < '0' || c > '9')
            return false;
    return true;
}

} // namespace

const ::dil::json::Value& at(const ::dil::json::Value& root, const char* pointer, bool& found)
{
    const ::dil::json::Value* node = &root;

    for (const char* p = pointer; p && *p;)
    {
        if (*p != '/')
            break;   // dilc refuses a pointer that does not start with '/'

        const char*  slash = strchr(p + 1, '/');
        const size_t n     = slash ? (size_t)(slash - p - 1) : strlen(p + 1);
        const std::string step = unescape(p + 1, n);
        p                      = slash ? slash : p + 1 + n;

        if (node->is_array())
        {
            // An array is indexed by a number, and by nothing else.
            if (!all_digits(step))
            {
                found = false;
                return ::dil::json::Value::null();
            }
            const size_t i = (size_t)strtoull(step.c_str(), nullptr, 10);
            if (i >= node->size())
            {
                found = false;
                return ::dil::json::Value::null();
            }
            node = &(*node)[i];
            continue;
        }

        if (!node->is_object() || !node->has(step))
        {
            found = false;
            return ::dil::json::Value::null();
        }
        node = &(*node)[step];
    }

    // A null is an absent member as far as a declared one is concerned, so a
    // default covers both and neither is a surprise.
    found = !node->is_null();
    return *node;
}

//-----------------------------------------------------------------------------
// A value, in the declared type
//-----------------------------------------------------------------------------

namespace {

void wrong(Ctx& ctx, const char* where, const char* want, const ::dil::json::Value& v)
{
    ctx.fail(Failure::BadMember, std::string(where ? where : "?") + " is declared " + want +
                                     ", and the answer has " +
                                     ::dil::json::type_name(v.type()));
}

// The whole of the text, as a number, or nothing: "7 " and "7x" are not 7.
bool whole_int(const std::string& s, int64_t& out)
{
    if (s.empty())
        return false;
    char*           end = nullptr;
    errno               = 0;
    const long long v   = strtoll(s.c_str(), &end, 10);
    // strtoll skips leading space and pins what is too big to the end of the
    // range, either of which "the whole of the text" is not.
    if (end != s.c_str() + s.size() || errno == ERANGE || isspace((unsigned char)s[0]))
        return false;
    out = (int64_t)v;
    return true;
}

bool whole_real(const std::string& s, double& out)
{
    if (s.empty())
        return false;
    char*        end = nullptr;
    const double v   = strtod(s.c_str(), &end);
    if (end != s.c_str() + s.size() || isspace((unsigned char)s[0]))
        return false;
    out = v;
    return true;
}

} // namespace

bool as_string(const ::dil::json::Value& v, const char* where, std::string& out, Ctx& ctx)
{
    switch (v.type())
    {
    case ::dil::json::Type::String:
        out = v.str();
        return true;

    case ::dil::json::Type::Int:
    case ::dil::json::Type::Double:
        // dump() prints the shortest text that reads back as the same number,
        // which is what the server would have sent had it quoted it.
        out = v.dump();
        return true;

    case ::dil::json::Type::Bool:
        out = v.to_bool() ? "true" : "false";
        return true;

    default:
        break;
    }
    wrong(ctx, where, "string", v);
    return false;
}

bool as_int(const ::dil::json::Value& v, const char* where, int64_t& out, Ctx& ctx)
{
    switch (v.type())
    {
    case ::dil::json::Type::Int:
    case ::dil::json::Type::Double:
        out = v.to_int();
        return true;

    case ::dil::json::Type::Bool:
        out = v.to_bool() ? 1 : 0;
        return true;

    case ::dil::json::Type::String:
        if (whole_int(v.str(), out))
            return true;
        ctx.fail(Failure::BadMember, std::string(where ? where : "?") +
                                         " is declared int, and the answer has \"" + v.str() +
                                         "\"");
        return false;

    default:
        break;
    }
    wrong(ctx, where, "int", v);
    return false;
}

bool as_real(const ::dil::json::Value& v, const char* where, double& out, Ctx& ctx)
{
    switch (v.type())
    {
    case ::dil::json::Type::Int:
    case ::dil::json::Type::Double:
        out = v.to_double();
        return true;

    case ::dil::json::Type::Bool:
        out = v.to_bool() ? 1.0 : 0.0;
        return true;

    case ::dil::json::Type::String:
        if (whole_real(v.str(), out))
            return true;
        ctx.fail(Failure::BadMember, std::string(where ? where : "?") +
                                         " is declared real, and the answer has \"" + v.str() +
                                         "\"");
        return false;

    default:
        break;
    }
    wrong(ctx, where, "real", v);
    return false;
}

bool as_bool(const ::dil::json::Value& v, const char* where, bool& out, Ctx& ctx)
{
    switch (v.type())
    {
    case ::dil::json::Type::Bool:
        out = v.to_bool();
        return true;

    case ::dil::json::Type::Int:
    case ::dil::json::Type::Double:
        // An API that answers 1 for true is a thing that happens.
        out = v.to_double() != 0.0;
        return true;

    case ::dil::json::Type::String:
    {
        const std::string& s = v.str();
        if (s == "true" || s == "1")  { out = true;  return true; }
        if (s == "false" || s == "0") { out = false; return true; }
        ctx.fail(Failure::BadMember, std::string(where ? where : "?") +
                                         " is declared bool, and the answer has \"" + s + "\"");
        return false;
    }

    default:
        break;
    }
    wrong(ctx, where, "bool", v);
    return false;
}

bool as_string_list(const ::dil::json::Value& v, const char* where, std::vector<std::string>& out,
                    Ctx& ctx)
{
    if (!v.is_array())
    {
        wrong(ctx, where, "list<string>", v);
        return false;
    }

    out.clear();
    out.reserve(v.size());
    for (const ::dil::json::Value& e : v)
    {
        std::string one;
        if (!as_string(e, where, one, ctx))
            return false;
        out.push_back(std::move(one));
    }
    return true;
}

bool expect_array(const ::dil::json::Value& v, const char* where, Ctx& ctx)
{
    if (v.is_array())
        return true;
    wrong(ctx, where, "a list", v);
    return false;
}

bool expect_object(const ::dil::json::Value& v, const char* where, Ctx& ctx)
{
    if (v.is_object())
        return true;
    wrong(ctx, where, "an object", v);
    return false;
}

} // namespace map
} // namespace req
} // namespace net
} // namespace dil
