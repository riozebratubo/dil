// localeCompare -- see dil_builtins.h. Its own translation unit, so the root
// collation table (dil_collate_root.cpp) reaches only an app that compares
// strings by language.

#include "dil/runtime/dil_builtins.h"
#include "dil/runtime/dil_collate.h"

namespace dil {

int str_locale_compare(const std::string& a, const std::string& b, const std::string& locale,
                       const std::string& options)
{
    const int c = collate::compare(a, b, collate::parse_options(options), locale.empty() ? nullptr : locale.c_str());
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

int str_collate(const std::string& a, const std::string& b) { return collate::compare(a, b); }

} // namespace dil
