// qt2dil - classification of what dilc refuses; see qt2dil_audit.h.
#include "qt2dil_audit.h"

#include <regex>

namespace qt2dil {

Classified classify_diag(const std::string& msg)
{
    Classified c;
    std::smatch m;
    // `unknown element 'Foo'` and the near-miss forms dilc words it with
    static const std::regex el1("(?:unknown|no such|not an) element(?: kind)? '([A-Za-z0-9_.]+)'");
    static const std::regex el2("'([A-Za-z0-9_.]+)' is not an element");
    static const std::regex prop("(?:unknown|no) property '([A-Za-z0-9_.]+)'(?: on| for| in)? ?'?([A-Za-z0-9_.]*)");
    if (std::regex_search(msg, m, el1) || std::regex_search(msg, m, el2))
    {
        c.category = "gap";
        c.rule     = "element";
        c.name     = m[1];
        return c;
    }
    if (std::regex_search(msg, m, prop))
    {
        c.category = "gap";
        c.rule     = "property";
        c.name     = std::string(m[2]).empty() ? std::string(m[1]) : std::string(m[2]) + "." + std::string(m[1]);
        return c;
    }
    return c;
}

} // namespace qt2dil
