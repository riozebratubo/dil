// \p{...} and \P{...}: the Unicode property sets a regular expression names.
// dilc links this, so a pattern written out takes any property
// and carries only the ranges it uses; an app links it with REGEX_UNICODE, for
// patterns made while running. Without it the parser refuses \p, saying so.
//
// The tables are dil_regex_props_tables.h, generated from Unicode 16.0 by
// tests/text-strings/gen_regex_props.py. Names are JavaScript's: exact, with no
// loose matching, `\p{Script=Greek}`, `\p{sc=Grek}`, `\p{L}`, `\p{Emoji}`.

#include <string.h>

#include "dil/runtime/dil_regex.h"
#include "dil/runtime/dil_regex_props_tables.h"

namespace dil {
namespace re {
namespace {

template <class T, size_t N>
const T* find_name(const T (&table)[N], const std::string& name)
{
    size_t lo = 0, hi = N;
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        const int    c   = strcmp(table[mid].name, name.c_str());
        if (c == 0)
            return &table[mid];
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return nullptr;
}

void decode(uint32_t set, std::vector<Range>& out)
{
    const props::Set& s = props::kSets[set];
    const uint8_t*    p = props::kData + s.offset;
    auto varint = [&p]() {
        uint32_t v = 0;
        int      shift = 0;
        for (;;)
        {
            const uint8_t b = *p++;
            v |= (uint32_t)(b & 0x7F) << shift;
            if (!(b & 0x80))
                return v;
            shift += 7;
        }
    };
    int64_t prev = -1;
    for (uint32_t i = 0; i < s.count; ++i)
    {
        const uint32_t lo = (uint32_t)(prev + 1 + (int64_t)varint());
        const uint32_t hi = lo + varint();
        out.push_back({ lo, hi });
        prev = hi;
    }
}

bool lookup(const std::string& name, const std::string& value, std::vector<Range>& out,
            std::string& error)
{
    if (value.empty())
    {
        // A lone name: a General_Category value, or a binary property.
        if (const props::GcName* g = find_name(props::kGcNames, name))
        {
            for (int i = 0; i < 30; ++i)
                if (g->mask & (1u << i))
                    decode(props::kGcSet[i], out);
            return true;
        }
        if (const props::BinName* b = find_name(props::kBinNames, name))
        {
            decode(b->set, out);
            return true;
        }
        error = "\\p{" + name + "}: '" + name + "' is neither a General_Category value nor a "
                "binary property (names are exact: \\p{Lu}, \\p{Letter}, \\p{Emoji})";
        return false;
    }
    if (name == "General_Category" || name == "gc")
    {
        if (const props::GcName* g = find_name(props::kGcNames, value))
        {
            for (int i = 0; i < 30; ++i)
                if (g->mask & (1u << i))
                    decode(props::kGcSet[i], out);
            return true;
        }
        error = "\\p{" + name + "=" + value + "}: '" + value + "' is not a General_Category value";
        return false;
    }
    if (name == "Script" || name == "sc" || name == "Script_Extensions" || name == "scx")
    {
        const bool             ext = name == "Script_Extensions" || name == "scx";
        const props::ScName*   s   = find_name(props::kScNames, value);
        const uint16_t         set = s ? (ext ? s->scx : s->sc) : 0xFFFF;
        if (s && set != 0xFFFF)
        {
            decode(set, out);
            return true;
        }
        if (s)
            return true;   // a script no code point has (yet): the empty set
        error = "\\p{" + name + "=" + value + "}: '" + value + "' is not a script";
        return false;
    }
    error = "\\p{" + name + "=" + value + "}: a property with a value is General_Category (gc), "
            "Script (sc) or Script_Extensions (scx)";
    return false;
}

// Installed before main(): the parser asks through re::g_property, which stays
// null in an app that does not link this file. A static library drops an object
// nothing names, so dilc (whose core is one) also calls link_properties().
struct Install
{
    Install() { g_property = &lookup; }
} install_;

} // namespace

void link_properties()
{
    g_property = &lookup;
}
} // namespace re
} // namespace dil
