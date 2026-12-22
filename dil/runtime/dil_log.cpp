// dil::log -- see dil_log.h.

#include "dil_log.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace dil {

namespace {

// At namespace scope, constant-initialised: DIL builds with
// -fno-threadsafe-statics and any thread may log first.
std::atomic<LogHook> g_hook{ nullptr };

void write(LogLevel level, const char* tag, const char* text)
{
    const LogHook hook = g_hook.load(std::memory_order_acquire);
    if (hook && hook(level, tag, text))
        return;
#ifdef __ANDROID__
    int prio = ANDROID_LOG_INFO;
    switch (level)
    {
    case LogLevel::Debug: prio = ANDROID_LOG_DEBUG; break;
    case LogLevel::Info: prio = ANDROID_LOG_INFO; break;
    case LogLevel::Warning: prio = ANDROID_LOG_WARN; break;
    case LogLevel::Error: prio = ANDROID_LOG_ERROR; break;
    }
    __android_log_write(prio, tag, text);
#else
    fprintf(stderr, "%s: %s\n", tag, text);
    fflush(stderr);
#endif
}

void vlog(LogLevel level, const char* tag, const char* fmt, va_list ap)
{
    char    small[512];
    va_list again;
    va_copy(again, ap);
    const int n = vsnprintf(small, sizeof small, fmt, ap);
    if (n < 0)
    {
        va_end(again);
        write(level, tag, fmt);
        return;
    }
    if ((size_t)n < sizeof small)
    {
        va_end(again);
        write(level, tag, small);
        return;
    }
    char* big = (char*)malloc((size_t)n + 1);
    if (!big)
    {
        va_end(again);
        write(level, tag, small);   // truncated beats nothing
        return;
    }
    vsnprintf(big, (size_t)n + 1, fmt, again);
    va_end(again);
    write(level, tag, big);
    free(big);
}

} // namespace

void log(LogLevel level, const char* tag, const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vlog(level, tag, fmt, ap);
    va_end(ap);
}

#define DIL_LOG_LEVEL_FN(name, level)                 \
    void name(const char* tag, const char* fmt, ...)  \
    {                                                 \
        va_list ap;                                   \
        va_start(ap, fmt);                            \
        vlog(level, tag, fmt, ap);                    \
        va_end(ap);                                   \
    }
DIL_LOG_LEVEL_FN(log_debug, LogLevel::Debug)
DIL_LOG_LEVEL_FN(log_info, LogLevel::Info)
DIL_LOG_LEVEL_FN(log_warning, LogLevel::Warning)
DIL_LOG_LEVEL_FN(log_error, LogLevel::Error)
#undef DIL_LOG_LEVEL_FN

void log_text(LogLevel level, const char* tag, const char* text)
{
    write(level, tag, text ? text : "");
}

LogHook set_log_hook(LogHook hook)
{
    return g_hook.exchange(hook, std::memory_order_acq_rel);
}

} // namespace dil
