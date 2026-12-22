// Wait for a debugger before the app starts.
//
// Debug builds only (DIL_DEBUG_BUILD, set by `build.ps1 -Debug` /
// `build.sh --debug`); a release build has none of this. A breakpoint in a
// component's constructor, its first flush or Component.onCompleted runs
// before any debugger could attach by hand. Asked for, the app holds at the
// top of its entry point until one has, then goes on as usual.
//
//   Windows   the exe is started with --dil-wait-debugger
//   Android   `adb shell setprop debug.dil.wait <package>` before the start
//             (DIL apps may have no Java for `am start -D` to stop); DILdbg
//             clears it again once it is attached
//
// The wait gives up after a minute and the app runs, so a forgotten switch
// costs a pause rather than a hung app.
#pragma once

#if defined(DIL_DEBUG_BUILD)

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#include <cwchar>
#elif defined(__ANDROID__)
#include <android/log.h>
#include <sys/system_properties.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#endif

namespace dil {
namespace debug_wait {

constexpr int kTimeoutMs = 60000;

#if defined(_WIN32)

inline bool asked()
{
    int     argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    bool    yes  = false;
    for (int i = 1; argv && i < argc; ++i)
        if (std::wcscmp(argv[i], L"--dil-wait-debugger") == 0)
            yes = true;
    if (argv)
        ::LocalFree(argv);
    return yes;
}

inline void hold()
{
    if (!asked())
        return;
    ::OutputDebugStringW(L"DIL: waiting for a debugger (--dil-wait-debugger)\n");
    for (int waited = 0; !::IsDebuggerPresent() && waited < kTimeoutMs; waited += 50)
        ::Sleep(50);
}

#elif defined(__ANDROID__)

// Whether something is ptrace-attached: TracerPid in /proc/self/status.
inline bool traced()
{
    FILE* f = std::fopen("/proc/self/status", "r");
    if (!f)
        return false;
    char line[256];
    bool yes = false;
    while (std::fgets(line, sizeof line, f))
        if (std::strncmp(line, "TracerPid:", 10) == 0)
        {
            yes = std::atoi(line + 10) != 0;
            break;
        }
    std::fclose(f);
    return yes;
}

inline void hold()
{
    char want[PROP_VALUE_MAX] = {};
    if (__system_property_get("debug.dil.wait", want) <= 0)
        return;
    // The process name is the package: /proc/self/cmdline up to the first NUL.
    char  me[256] = {};
    FILE* f       = std::fopen("/proc/self/cmdline", "r");
    if (f)
    {
        const size_t n = std::fread(me, 1, sizeof me - 1, f);
        me[n] = 0;
        std::fclose(f);
    }
    if (std::strcmp(want, me) != 0 && std::strcmp(want, "*") != 0)
        return;
    __android_log_print(ANDROID_LOG_INFO, "DIL", "waiting for a debugger (debug.dil.wait=%s)", want);
    for (int waited = 0; !traced() && waited < kTimeoutMs; waited += 50)
        ::usleep(50 * 1000);
    __android_log_print(ANDROID_LOG_INFO, "DIL", traced() ? "debugger attached" : "no debugger came; running");
}

#else

inline void hold() {}

#endif

} // namespace debug_wait
} // namespace dil

#endif // DIL_DEBUG_BUILD
