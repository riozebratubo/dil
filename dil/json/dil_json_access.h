// dil::json, inside: what the two parsers may do to a Value that nobody else
// may. Not part of the API -- dil_json.cpp and dil_json_stream.cpp include it,
// and nothing else should.
//
// An object being parsed has its members appended directly rather than through
// set(), which looks each name up and so is quadratic over a big object. The
// parsers do the duplicate check themselves, with an index once the object is
// large enough to need one.
//
// And the two conversions between a double and JSON's text for it, which
// both parsers and the printer share. JSON's decimal point is '.', whatever
// the process's locale: strtod and printf follow LC_NUMERIC, and under one
// with a decimal comma "1.5" read as 1 and 1.5 printed as "1,5" -- which is
// not JSON. Nothing in DIL sets such a locale; an app, or a library it loads,
// may. (Not strtod_l or from_chars: neither is there on every system DIL
// builds for.)
#pragma once

#include "dil/json/dil_json.h"

#include <locale.h>
#include <stdlib.h>
#include <string.h>

namespace dil {
namespace json {

// The locale's decimal point when it is not ".", else null.
inline const char* odd_decimal_point_()
{
    const struct lconv* lc = localeconv();
    const char*         dp = lc ? lc->decimal_point : nullptr;
    return dp && *dp && strcmp(dp, ".") != 0 ? dp : nullptr;
}

// `text` is a number in JSON's grammar, already checked: its value.
inline double parse_double_(const std::string& text)
{
    const char* dp = odd_decimal_point_();
    if (!dp)
        return strtod(text.c_str(), nullptr);
    const size_t at = text.find('.');
    if (at == std::string::npos)
        return strtod(text.c_str(), nullptr);
    std::string local = text;
    local.replace(at, 1, dp);
    return strtod(local.c_str(), nullptr);
}

// What printf wrote for a double, in `buf`: its value read back (as printf's
// own locale wrote it).
inline double reread_printed_(const char* buf) { return strtod(buf, nullptr); }

// What printf wrote for a double, as JSON writes it: the locale's decimal
// point made '.'.
inline void json_decimal_point_(std::string& printed)
{
    if (const char* dp = odd_decimal_point_())
    {
        const size_t at = printed.find(dp);
        if (at != std::string::npos)
            printed.replace(at, strlen(dp), ".");
    }
}

struct ParseAccess
{
    static Value::Members& members(Value& v) { return v.o_; }

    // The parser's own name index, once the object is complete: the Value's
    // lookups use it from then on (it is taken only if it covers every member).
    static void adopt_index(Value& v, std::unordered_map<std::string, size_t>&& index)
    {
        if (index.size() == v.o_.size() && v.o_.size() >= Value::kIndexFrom)
            v.idx_.reset(new Value::KeyIndex(std::move(index)));
    }
};

} // namespace json
} // namespace dil
