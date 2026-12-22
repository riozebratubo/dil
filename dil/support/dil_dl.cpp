#include "dil/support/dil_dl.h"

#include "dil/runtime/dil_log.h"

namespace dil {
namespace dl {

void* open_first(const char* const* sonames)
{
    for (; *sonames; ++sonames)
        if (void* h = ::dlopen(*sonames, RTLD_NOW | RTLD_LOCAL))
            return h;
    return nullptr;
}

void log_absent(const char* what, const char* detail)
{
    dil::log_info("dil", "%s: not available (%s)", what, detail ? detail : "");
}

} // namespace dl
} // namespace dil
