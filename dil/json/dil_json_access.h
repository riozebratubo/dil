// dil::json, inside: what the two parsers may do to a Value that nobody else
// may. Not part of the API -- dil_json.cpp and dil_json_stream.cpp include it,
// and nothing else should.
//
// An object being parsed has its members appended directly rather than through
// set(), which looks each name up and so is quadratic over a big object. The
// parsers do the duplicate check themselves, with an index once the object is
// large enough to need one.
#pragma once

#include "dil/json/dil_json.h"

namespace dil {
namespace json {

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
