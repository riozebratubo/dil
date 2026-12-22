#pragma once

// The shared half of dil::platform::system_info() (dil_screen.h's SystemInfo):
// the facts a build knows without asking, the preview's stand-in for another
// system, and keeping the answer. Each backend (dil_platform_desktop.cpp,
// dil_platform_android.cpp) includes this once and passes its own fill, so a
// build linking a backend without the screen runtime (an app's tests) still
// has all of it.

#include <cstring>

#include "dil/runtime/dil_screen.h"

namespace dil {
namespace platform {
namespace system_info_detail {

// The processor the build was compiled for: what is known before asking.
inline const char* build_arch()
{
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__arm__) || defined(_M_ARM)
    return "arm";
#elif defined(__x86_64__) || defined(_M_X64)
    return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
    return "i386";
#elif defined(__riscv) && __riscv_xlen == 64
    return "riscv64";
#else
    return "";
#endif
}

// A product type and a plain name for each of os_name()'s systems.
inline void build_facts(SystemInfo& s, const char* os)
{
    s.arch = build_arch();
    if (std::strcmp(os, "android") == 0)      { s.product_type = "android"; s.name = "Android"; }
    else if (std::strcmp(os, "ios") == 0)     { s.product_type = "ios";     s.name = "iOS"; }
    else if (std::strcmp(os, "osx") == 0)     { s.product_type = "macos";   s.name = "macOS"; }
    else if (std::strcmp(os, "windows") == 0) { s.product_type = "windows"; s.name = "Windows"; }
    else                                      { s.product_type = "unknown"; s.name = "Linux"; }
}

} // namespace system_info_detail

// The build's own facts, then `fill` for what the system says, kept after the
// first call; while a host shows another system's screen (os_override(), the
// preview's `--os ios`), that system as far as it can be known without one.
inline const SystemInfo& system_info_from(void (*fill)(SystemInfo& info))
{
    using namespace system_info_detail;
    if (os_override())
    {
        static SystemInfo  shown;
        static const char* for_os = nullptr;
        if (for_os != os_override())
        {
            shown = SystemInfo{};
            build_facts(shown, os_override());
            // A phone's processor, whatever this one is.
            shown.arch       = "arm64";
            for_os           = os_override();
        }
        return shown;
    }
    static SystemInfo real;
    static bool       filled = false;
    if (!filled)
    {
        build_facts(real, os_name());
        if (fill)
            fill(real);
        filled = true;
    }
    return real;
}

} // namespace platform
} // namespace dil
