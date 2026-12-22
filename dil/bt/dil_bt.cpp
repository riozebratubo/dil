// dil::bt -- the parts that are the same everywhere. See dil_bt.h.

#include "dil/bt/dil_bt.h"

namespace dil {
namespace bt {

const char* power_name(Power p)
{
    switch (p)
    {
    case Power::Unsupported: return "unsupported";
    case Power::Off:         return "off";
    case Power::TurningOn:   return "turning on";
    case Power::On:          return "on";
    case Power::TurningOff:  return "turning off";
    }
    return "unsupported";
}

namespace {

bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }

bool all_hex(const std::string& s)
{
    for (char c : s)
        if (!is_hex(c))
            return false;
    return !s.empty();
}

} // namespace

std::string uuid(const std::string& in)
{
    std::string s;
    s.reserve(in.size());
    for (char c : in)
    {
        if (c == ' ' || c == '\t' || c == '{' || c == '}')
            continue;
        s += (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    if (s.size() > 2 && s[0] == '0' && s[1] == 'x')
        s.erase(0, 2);
    static const char kBase[] = "-0000-1000-8000-00805f9b34fb";
    if (s.size() == 4 && all_hex(s))
        return "0000" + s + kBase;
    if (s.size() == 8 && all_hex(s))
        return s + kBase;
    return s;
}

} // namespace bt
} // namespace dil
